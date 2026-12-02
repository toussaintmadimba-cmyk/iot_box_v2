#include "../../iot_box/src/communication/gsm.h"
#include "../../iot_box/src/sensors/rtc_sync_logic.h"

#include <cassert>
#include <cstdio>
#include <deque>
#include <string>

using namespace djua;

static int64_t epoch(uint16_t year, uint8_t month, uint8_t day,
                     uint8_t hour, uint8_t minute, uint8_t second) {
    int64_t value = 0;
    assert(rtcCalendarToEpoch({year, month, day, hour, minute, second}, 0, value));
    return value;
}

struct AtFake : GsmIo {
    std::deque<char> rx;
    std::string tx;
    int available() override { return static_cast<int>(rx.size()); }
    int read() override { const char c = rx.front(); rx.pop_front(); return c; }
    bool write(const char* data, size_t length) override { tx.append(data, length); return true; }
    void feed(const char* data) { while (*data) rx.push_back(*data++); }
};

static void makeReady(GsmEngine& engine, AtFake& io) {
    engine.begin(true, 0);
    engine.update(0);
    const char* response[] = {"OK", "OK", "OK", "+CPIN: READY\r\nOK",
        "+CEREG: 0,1\r\nOK", "+CREG: 0,0\r\nOK", "+CSMS: 0,1,1,0\r\nOK",
        "+CSCA: \"+243810000000\",145\r\nOK", "OK", "OK", "OK"};
    for (uint32_t i = 0; i < 11; ++i) {
        io.feed(response[i]); io.feed("\r\n"); engine.update(i + 1);
    }
    assert(engine.ready());
}

static void cclkTests() {
    ModemTime local, utc;
    assert(parseCclk("+CCLK: \"26/02/28,12:34:56+01\"", local));
    assert(local.year == 2026 && local.month == 2 && local.day == 28 && local.offsetMinutes == 15);
    assert(modemTimeToUtc(local, utc) && utc.hour == 12 && utc.minute == 19 && utc.offsetMinutes == 0);

    assert(parseCclk("+CCLK: \"26/06/15,12:34:56-04\"", local));
    assert(local.offsetMinutes == -60 && modemTimeToUtc(local, utc));
    assert(utc.hour == 13 && utc.minute == 34);
    assert(parseCclk("+CCLK: \"26/06/15,12:34:56+00\"", local));
    assert(local.offsetMinutes == 0);
    assert(parseCclk("+CCLK: \"26/06/15,12:34:5600\"", local));
    assert(local.offsetMinutes == 0);
    assert(parseCclk("+CCLK: \"26/06/15,12:34:56+00\"\r\n", local));

    assert(!parseCclk("+CCLK: \"04/01/01,00:00:12+00\"", local));
    assert(!parseCclk("+CCLK: \"25/12/01,12:00:00+00\"", local));
    assert(!parseCclk("+CCLK: \"26/13/01,12:00:00+00\"", local));
    assert(!parseCclk("+CCLK: \"26/02/30,12:00:00+00\"", local));
    assert(parseCclk("+CCLK: \"28/02/29,12:00:00+00\"", local)); // 2028 est bissextile.
    assert(!parseCclk("+CCLK: \"26/02/28,24:00:00+00\"", local));
    assert(!parseCclk("+CCLK: \"26/02/28,12:60:00+00\"", local));
    assert(!parseCclk("+CCLK: \"26/02/28,12:00:60+00\"", local));
    assert(!parseCclk("+CCLK: \"26/02/28,12:00:00+57\"", local));
    assert(!parseCclk("+CCLK: \"26/02/28,12:00:00+0", local));
    assert(!parseCclk("+CCLK: 26/02/28,12:00:00+00", local));
    assert(!parseCclk("+CCLK: \"26/02/28,12:00:00+00\"junk", local));
    puts("PASS CCLK: offsets, syntax, calendar bounds, stale defaults, CRLF");
}

static void calendarTests() {
    RtcCalendarTime local;
    assert(rtcUtcToLocal({2026, 1, 1, 0, 30, 0}, 60, local));
    assert(local.year == 2026 && local.month == 1 && local.day == 1 && local.hour == 1 && local.minute == 30);
    assert(rtcUtcToLocal({2026, 1, 31, 23, 30, 0}, 60, local));
    assert(local.month == 2 && local.day == 1 && local.hour == 0 && local.minute == 30);
    assert(rtcUtcToLocal({2028, 2, 28, 23, 30, 0}, 60, local));
    assert(local.year == 2028 && local.month == 2 && local.day == 29 && local.hour == 0 && local.minute == 30);
    assert(rtcUtcToLocal({2026, 12, 31, 23, 30, 0}, 60, local));
    assert(local.year == 2027 && local.month == 1 && local.day == 1 && local.hour == 0 && local.minute == 30);
    assert(!rtcUtcToLocal({2028, 2, 30, 0, 0, 0}, 60, local));
    puts("PASS UTC->local: minuit, fin de mois, annee bissextile, nouvel an");
}

static void decisionTests() {
    const int64_t base = epoch(2026, 5, 1, 12, 0, 0);
    assert(rtcSyncDue(false, false, 0, 0, 60000, 21600000));
    assert(!rtcSyncDue(false, true, 59999, 0, 60000, 21600000));
    assert(rtcSyncDue(false, true, 60000, 0, 60000, 21600000));
    assert(!rtcSyncDue(true, true, 21599999, 0, 60000, 21600000));
    assert(rtcSyncDue(true, true, 21600000, 0, 60000, 21600000));
    assert(rtcSyncDue(false, true, 49, UINT32_MAX - 10U, 60, 100)); // millis wrap

    auto decision = decideRtcSync(true, base, true, base + 5, false, 0, 2026, 5, 31536000);
    assert(decision.disposition == RtcSyncDisposition::WithinDrift && decision.source == RtcSyncSource::Gps);
    decision = decideRtcSync(true, base, true, base + 6, false, 0, 2026, 5, 31536000);
    assert(decision.disposition == RtcSyncDisposition::Write);
    decision = decideRtcSync(false, 0, true, base, true, base + 61, 2026, 5, 31536000);
    assert(decision.disposition == RtcSyncDisposition::Incoherent);
    decision = decideRtcSync(false, 0, true, base, true, base + 60, 2026, 5, 31536000);
    assert(decision.disposition == RtcSyncDisposition::Write && decision.source == RtcSyncSource::Gps);
    decision = decideRtcSync(true, base, false, 0, true, base + 31536001LL, 2026, 5, 31536000);
    assert(decision.disposition == RtcSyncDisposition::ExcessiveJump && decision.source == RtcSyncSource::Gsm);
    decision = decideRtcSync(true, base, true, base + 31536001LL, false, 0, 2026, 5, 31536000);
    assert(decision.disposition == RtcSyncDisposition::Write && decision.source == RtcSyncSource::Gps);
    decision = decideRtcSync(false, 0, true, epoch(2025, 12, 31, 23, 0, 0), false, 0,
                             2026, 5, 31536000);
    assert(decision.disposition == RtcSyncDisposition::Implausible);
    puts("PASS decision: priority, drift, plausibility, disagreement, jump, intervals");
}

static void engineTests() {
    AtFake io;
    GsmEngine engine(io, 10000, 120000, 30000, 5000);
    makeReady(engine, io);
    assert(engine.requestClock(20));
    assert(!engine.serviceClockRequest(20, false));
    assert(engine.ready()); // Une file SMS non vide garde la main.
    assert(engine.serviceClockRequest(21, true));
    assert(engine.state() == GsmState::ClockQuery && io.tx.find("AT+CCLK?\r") != std::string::npos);
    io.feed("+CCLK: \"26/06/15,12:34:56+04\"\r\nOK\r\n"); engine.update(22);
    ModemTime received;
    assert(engine.ready() && engine.fault() == GsmFault::None && engine.takeClock(received));
    assert(received.offsetMinutes == 60 && received.hour == 12);

    assert(engine.requestClock(30) && engine.serviceClockRequest(30, true));
    io.feed("ERROR\r\n"); engine.update(31);
    assert(engine.ready() && engine.fault() == GsmFault::None && engine.takeResult() == GsmResult::None);
    assert(engine.requestClock(40) && engine.serviceClockRequest(40, true));
    engine.update(5041);
    assert(engine.ready() && engine.fault() == GsmFault::None && !engine.takeClock(received));

    assert(engine.requestNetworkTimeSync(6000));
    assert(engine.serviceClockRequest(6000, true));
    assert(io.tx.find("AT+CLTS=1\r") != std::string::npos);
    io.feed("ERROR\r\n"); engine.update(6001);
    assert(engine.ready() && engine.fault() == GsmFault::None);
    puts("PASS GsmEngine: idle arbitration, CCLK success/error/timeout, optional CLTS");
}

int main() {
    cclkTests();
    calendarTests();
    decisionTests();
    engineTests();
}
