// Tests host D2C : codec, file NVS, AT+CSQ et moniteur de composants.
// Sans argument : scenarios internes. Avec "encode"/"decode" : pilote des vecteurs.
#include "../../iot_box/src/communication/d2_codec.h"
#include "../../iot_box/src/communication/d2_store.h"
#include "../../iot_box/src/communication/gsm.h"
#include "../../iot_box/src/status/component_monitor.h"
#include "../sms/host_crypto.h"
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iostream>
#include <map>
#include <string>
#include <vector>
using namespace djua;

static uint8_t testKey[32];
struct MemoryStore : D2Store {
    std::map<std::string, std::vector<uint8_t>> records;
    ReadResult read(const char* name, void* out, size_t size) override {
        const auto found = records.find(name);
        if (found == records.end()) return ReadResult::Missing;
        if (found->second.size() != size) return ReadResult::Error;
        memcpy(out, found->second.data(), size); return ReadResult::Ok;
    }
    bool write(const char* name, const void* data, size_t size) override {
        const auto* bytes = static_cast<const uint8_t*>(data);
        records[name] = {bytes, bytes + size}; return true;
    }
};
struct FakeUart : GsmIo {
    std::deque<char> rx;
    std::string tx;
    int available() override { return static_cast<int>(rx.size()); }
    int read() override { if (rx.empty()) return -1; const char c = rx.front(); rx.pop_front(); return c; }
    bool write(const char* p, size_t n) override { tx.append(p, n); return true; }
    void feed(const std::string& data) { for (char c : data) rx.push_back(c); }
};
static void ready(GsmEngine& gsm, FakeUart& io, uint32_t now = 0) {
    gsm.begin(true, now); gsm.update(now);
    for (int i = 0; i < 11; ++i) {
        io.feed(i == 3 ? "+CPIN: READY\r\nOK\r\n" :
                i == 4 ? "ERROR\r\n" : // SIM800C : pas de CEREG
                i == 5 ? "+CREG: 0,1\r\nOK\r\n" :
                i == 6 ? "+CSMS: 0,1,1,1\r\nOK\r\n" :
                i == 7 ? "+CSCA: \"+243810000000\",145\r\nOK\r\n" : "OK\r\n");
        gsm.update(now);
    }
    assert(gsm.ready() && gsm.registered());
}
static D2CFrame change(uint8_t changed, uint8_t state, uint32_t faults = 0) {
    D2CFrame frame; strcpy(frame.device, "TEST-001");
    frame.sequence = 1; frame.rtc = 1765281600; frame.uptime = 1000;
    frame.changed = changed; frame.state = state; frame.faults = faults;
    frame.csq = 18; frame.flags = D2C_FLAG_RTC; return frame;
}

static void codecTests() {
    char sms[D2_SMS_CAPACITY];
    D2CFrame frame = change(d2cBit(D2CComponent::Battery) | d2cBit(D2CComponent::Ac), 0x7A, 8);
    assert(encodeD2C(frame, testKey, true, hostHmac, sms) == D2Error::Ok);
    D2CFrame back;
    assert(decodeD2C(sms, testKey, true, hostHmac, back) == D2Error::Ok);
    assert(!strcmp(back.device, "TEST-001") && back.changed == 0x05 && back.state == 0x7A &&
           back.faults == 8 && back.csq == 18 && back.rtc == 1765281600);
    // HMAC : un caractere modifie dans la partie signee invalide le message.
    std::string tampered = sms; tampered[tampered.find(",I,") + 1] = 'J';
    assert(decodeD2C(tampered.c_str(), testKey, true, hostHmac, back) == D2Error::AuthInvalid);
    // Cle absente : refuse si l'authentification est exigee.
    assert(encodeD2C(frame, nullptr, true, hostHmac, sms) == D2Error::AuthRequired);
    // Bornes : CSQ, quartet GPS, composant present avec defaut, bits reserves.
    frame.csq = 32; assert(encodeD2C(frame, testKey, true, hostHmac, sms) == D2Error::OutOfRange);
    frame.csq = 99; assert(encodeD2C(frame, testKey, true, hostHmac, sms) == D2Error::Ok);
    frame.faults = 8 | (4UL << 16); frame.state = 0x6A; frame.changed = 0x15;
    assert(encodeD2C(frame, testKey, true, hostHmac, sms) == D2Error::OutOfRange);
    frame = change(0x01, 0x7F, 8); assert(encodeD2C(frame, testKey, true, hostHmac, sms) == D2Error::FlagValueMismatch);
    frame = change(0x01, 0x7E, 8); frame.flags = 4;
    assert(encodeD2C(frame, testKey, true, hostHmac, sms) == D2Error::InvalidFlags);
    frame = change(0, 0x7F); assert(encodeD2C(frame, testKey, true, hostHmac, sms) == D2Error::FlagDependency);
    frame.flags |= D2C_FLAG_BOOT; assert(encodeD2C(frame, testKey, true, hostHmac, sms) == D2Error::Ok);
    // Pire cas : identifiant de 32 caracteres et valeurs maximales, <= 160 septets.
    frame = change(0x1F, 0x60, 0x9CCCC); memset(frame.device, 'A', 32); frame.device[32] = 0;
    frame.sequence = frame.uptime = UINT32_MAX; frame.rtc = 4102444799UL; frame.csq = 99;
    assert(encodeD2C(frame, testKey, true, hostHmac, sms) == D2Error::Ok);
    size_t septets = 0; assert(countD2Septets(sms, septets) == D2Error::Ok && septets <= 160);
    std::cout << "PASS D2C codec : HMAC, bornes, coherence, pire cas " << septets << " septets\n";
}

static void storeTests() {
    MemoryStore store; D2Journal journal(store, hostHmac);
    journal.begin(); assert(journal.provision("TEST-001", testKey, "+243810000001", "bench"));
    D2Error error;
    D2Frame periodicEvent; periodicEvent.event = true; periodicEvent.exit = true;
    assert(journal.enqueue(periodicEvent, error) == EnqueueResult::Stored);
    assert(journal.enqueueD2C(change(0x01, 0x7E, 8), error) == EnqueueResult::Stored);
    const auto* item = journal.at(1);
    assert(item && item->urgent && !strncmp(item->text, "D2C,TEST-001,2,", 15)); // sequence partagee avec D2E
    // Redemarrage avec un D2C en file : pas de D2_STORAGE_FAULT.
    D2Journal reboot(store, hostHmac); reboot.begin();
    assert(reboot.state() == D2State::Ready && reboot.count() == 2 && !strcmp(reboot.at(1)->text, item->text));
    // File pleine : refus explicite, aucun SMS existant remplace.
    while (reboot.count() < D2_QUEUE_CAPACITY) assert(reboot.enqueueD2C(change(0x01, 0x7E, 8), error) == EnqueueResult::Stored);
    const std::string first = reboot.at(0)->text;
    assert(reboot.enqueueD2C(change(0x01, 0x7E, 8), error) == EnqueueResult::Full);
    assert(reboot.count() == D2_QUEUE_CAPACITY && first == reboot.at(0)->text);
    // Erreur de codec : rien n'est stocke.
    assert(reboot.acceptedByModem(0));
    assert(reboot.enqueueD2C(change(0x01, 0x7F, 8), error) == EnqueueResult::CodecError &&
           error == D2Error::FlagValueMismatch && reboot.count() == D2_QUEUE_CAPACITY - 1);
    std::cout << "PASS D2C file NVS : urgent, sequence partagee, reboot, file pleine\n";
}

static void signalTests() {
    // Re-verification reseau espacee (1000 s) pour isoler le comportement CSQ.
    FakeUart io; GsmEngine gsm(io, 1000, 5000, 1000000, 2000, 60000);
    ready(gsm, io, 0);
    assert(gsm.signalQuality(0, 300000) == 99);
    assert(!gsm.serviceSignalQuery(10, false)); // file SMS non vide : jamais de CSQ
    io.tx.clear();
    assert(gsm.serviceSignalQuery(10, true) && io.tx == "AT+CSQ\r" && !gsm.ready());
    io.feed("+CSQ: 18,0\r\nOK\r\n"); gsm.update(20);
    assert(gsm.ready() && gsm.fault() == GsmFault::None && gsm.signalQuality(20, 300000) == 18);
    assert(!gsm.serviceSignalQuery(30000, true)); // cadence 60 s
    assert(gsm.serviceSignalQuery(60010, true));
    io.feed("ERROR\r\n"); gsm.update(60020); // ERROR : pas de defaut, valeur precedente conservee
    assert(gsm.ready() && gsm.fault() == GsmFault::None && gsm.registered() && gsm.signalQuality(60020, 300000) == 18);
    assert(gsm.serviceSignalQuery(120020, true)); gsm.update(122100); // timeout
    assert(gsm.ready() && gsm.fault() == GsmFault::None);
    assert(gsm.serviceSignalQuery(182100, true));
    io.feed("+CSQ: 99,99\r\nOK\r\n"); gsm.update(182110);
    assert(gsm.signalQuality(182110, 300000) == 99);
    assert(gsm.submit("+243810000001", "D2C,TEST", 182200)); // envoi SMS en cours
    assert(!gsm.serviceSignalQuery(400000, true));
    std::cout << "PASS AT+CSQ : basse priorite, ERROR/timeout sans defaut, valeur inconnue\n";
}

static ComponentMonitorConfig monitorConfig() {
    ComponentMonitorConfig config;
    config.lostCycles = 3; config.foundCycles = 3; config.minIntervalMs = 300000;
    config.lostAfterMs[static_cast<unsigned>(D2CComponent::Gps)] = 120000;
    config.lostAfterMs[static_cast<unsigned>(D2CComponent::Gsm)] = 120000;
    return config;
}
static ComponentSample allPresent() {
    ComponentSample sample;
    for (unsigned i = 0; i < COMPONENT_COUNT; ++i) sample.configured[i] = sample.present[i] = true;
    return sample;
}
static ComponentReport step(ComponentMonitor& monitor, const ComponentSample& sample, uint32_t now, bool accept = true) {
    const ComponentReport report = monitor.update(sample, now);
    if (report.emit && accept) monitor.acknowledge(report, now);
    return report;
}

static void monitorTests() {
    const uint8_t bat = d2cBit(D2CComponent::Battery), sol = d2cBit(D2CComponent::Solar);
    const uint8_t gps = d2cBit(D2CComponent::Gps), gsm = d2cBit(D2CComponent::Gsm);
    {   // Demarrage : trame initiale complete, reproposee tant qu'elle n'est pas en file.
        ComponentMonitor monitor(monitorConfig());
        ComponentSample sample = allPresent(); sample.present[0] = false; sample.fault[0] = 4;
        ComponentReport r = step(monitor, sample, 0, false);
        assert(r.emit && r.boot && r.changed == 0 && r.state == 0x7E && r.faults == 4);
        r = step(monitor, sample, 10000); assert(r.emit && r.boot);
        r = step(monitor, sample, 20000); assert(!r.emit);
    }
    {   // Anti-rebond : perdu apres 3 cycles, retrouve apres 3, delai minimal de 300 s.
        ComponentMonitor monitor(monitorConfig());
        ComponentSample sample = allPresent(); uint32_t t = 0;
        step(monitor, sample, t);
        sample.present[0] = false; sample.fault[0] = 9;
        assert(!step(monitor, sample, t += 10000).emit && !step(monitor, sample, t += 10000).emit);
        ComponentReport r = step(monitor, sample, t += 10000);
        assert(r.emit && !r.boot && r.changed == bat && r.state == (0x7F & ~bat) && r.faults == 9);
        const uint32_t lostAt = t;
        sample.present[0] = true; sample.fault[0] = 0;
        for (int i = 0; i < 3; ++i) assert(!step(monitor, sample, t += 10000).emit);
        while (t + 10000 - lostAt < 300000) assert(!step(monitor, sample, t += 10000).emit);
        r = step(monitor, sample, t += 10000);
        assert(r.emit && r.changed == bat && r.state == 0x7F && r.faults == 0 && t - lostAt >= 300000);
    }
    {   // Oscillation : jamais 3 cycles consecutifs, aucun D2C.
        ComponentMonitor monitor(monitorConfig());
        ComponentSample sample = allPresent(); uint32_t t = 0; step(monitor, sample, t);
        for (int i = 0; i < 30; ++i) {
            sample.present[2] = (i % 3) == 2;
            assert(!step(monitor, sample, t += 10000).emit);
        }
    }
    {   // Retour pendant le delai minimal puis nouvelle perte : rien a annoncer.
        ComponentMonitor monitor(monitorConfig());
        ComponentSample sample = allPresent(); uint32_t t = 0; step(monitor, sample, t);
        sample.present[2] = false;
        for (int i = 0; i < 3; ++i) step(monitor, sample, t += 10000);
        sample.present[2] = true;
        for (int i = 0; i < 3; ++i) step(monitor, sample, t += 10000);
        sample.present[2] = false;
        for (int i = 0; i < 40; ++i) assert(!step(monitor, sample, t += 10000).emit);
    }
    {   // Solaire de nuit : mesure valide a 0 V (fault None ou Range) n'est pas une absence.
        assert(!componentSensorMissing(0) && !componentSensorMissing(8) && !componentSensorMissing(7));
        assert(componentSensorMissing(4) && componentSensorMissing(9) && componentSensorMissing(5));
        ComponentMonitor monitor(monitorConfig());
        ComponentSample sample = allPresent(); uint32_t t = 0; step(monitor, sample, t);
        for (int i = 0; i < 360; ++i) {
            sample.present[1] = !componentSensorMissing(i % 2 ? 0 : 8);
            assert(!step(monitor, sample, t += 10000).emit);
        }
        sample.present[1] = !componentSensorMissing(4);
        for (int i = 0; i < 2; ++i) assert(!step(monitor, sample, t += 10000).emit);
        assert(step(monitor, sample, t += 10000).changed == sol);
    }
    {   // GPS : delai de grace au demarrage puis perte au temps.
        ComponentMonitor monitor(monitorConfig());
        ComponentSample sample = allPresent(); sample.present[4] = false; sample.fault[4] = D2C_GPS_NO_FIX;
        ComponentReport r = step(monitor, sample, 0);
        assert(r.boot && (r.state & gps) && r.faults == 0);
        uint32_t t = 0;
        while (t + 10000 < 120000) assert(!step(monitor, sample, t += 10000).emit);
        r = step(monitor, sample, t += 10000);
        assert(r.emit && r.changed == gps && r.faults == (9UL << 16));
    }
    {   // GSM perdu puis retrouve : le D2C de perte est cree pendant la coupure.
        ComponentMonitor monitor(monitorConfig());
        ComponentSample sample = allPresent(); uint32_t t = 0; step(monitor, sample, t);
        sample.present[6] = false;
        for (int i = 0; i < 11; ++i) assert(!step(monitor, sample, t += 10000).emit); // 110 s
        ComponentReport r = step(monitor, sample, t += 10000);
        assert(r.emit && r.changed == gsm && !(r.state & gsm));
        const uint32_t lostAt = t;
        sample.present[6] = true;
        while (t + 10000 - lostAt < 300000) assert(!step(monitor, sample, t += 10000).emit);
        r = step(monitor, sample, t += 10000);
        assert(r.emit && r.changed == gsm && (r.state & gsm));
    }
    {   // File refusee : le changement est repropose au cycle suivant.
        ComponentMonitor monitor(monitorConfig());
        ComponentSample sample = allPresent(); uint32_t t = 0; step(monitor, sample, t);
        sample.present[0] = false;
        for (int i = 0; i < 2; ++i) step(monitor, sample, t += 10000);
        assert(step(monitor, sample, t += 10000, false).changed == bat);
        assert(step(monitor, sample, t += 10000).changed == bat);
        assert(!step(monitor, sample, t += 10000).emit);
    }
    {   // Composant non installe : absent, defaut 1, jamais annonce.
        ComponentMonitor monitor(monitorConfig());
        ComponentSample sample = allPresent(); sample.configured[1] = sample.present[1] = false;
        ComponentReport r = step(monitor, sample, 0);
        assert(!(r.state & sol) && d2cFault(r.faults, 1) == 1);
        uint32_t t = 0;
        for (int i = 0; i < 50; ++i) assert(!step(monitor, sample, t += 10000).emit);
    }
    {   // Debordement de millis() : les durees restent correctes.
        ComponentMonitor monitor(monitorConfig());
        ComponentSample sample = allPresent(); uint32_t t = UINT32_MAX - 15000; step(monitor, sample, t);
        sample.present[6] = false;
        for (int i = 0; i < 11; ++i) assert(!step(monitor, sample, t += 10000).emit);
        assert(step(monitor, sample, t += 10000).changed == gsm);
    }
    std::cout << "PASS moniteur : demarrage, anti-rebond, delai minimal, oscillation, solaire de nuit, GPS, GSM, file refusee, wrap\n";
}

static void solarTests() {
    using L = SolarDaylight;
    const uint32_t cycle = 10000, hour = 3600000;
    {   // Nuit normale de 12 h, panneau branche : jamais absent.
        SolarPresence solar{SolarPresenceConfig{}}; uint32_t t = 0;
        for (float v = 40; v > 0.1F; v -= 0.25F) assert(solar.observe(v, L::Night, t += cycle)); // crepuscule ~27 min
        while (t < 12 * hour) assert(solar.observe(0.0F, L::Night, t += cycle));
        assert(solar.observe(5.0F, L::Day, t += cycle));
    }
    {   // Debranche en plein soleil : chute brutale, absent au cycle suivant.
        SolarPresence solar{SolarPresenceConfig{}}; uint32_t t = 0;
        assert(solar.observe(38.0F, L::Day, t += cycle));
        assert(!solar.observe(0.1F, L::Day, t += cycle));
        assert(!solar.observe(0.1F, L::Unknown, t += cycle)); // meme sans horloge
        assert(solar.observe(37.0F, L::Day, t += cycle));     // rebranche
    }
    {   // Debranche la nuit : decouvert le matin, 2 min apres 8 h.
        SolarPresence solar{SolarPresenceConfig{}}; uint32_t t = 0;
        for (int i = 0; i < 100; ++i) assert(solar.observe(0.0F, L::Night, t += cycle));
        for (int i = 0; i < 12; ++i) assert(solar.observe(0.0F, L::Day, t += cycle)); // 0 a 110 s
        assert(!solar.observe(0.0F, L::Day, t += cycle));
    }
    {   // Horloge invalide : secours apres 16 h sans tension.
        SolarPresence solar{SolarPresenceConfig{}}; uint32_t t = 0;
        assert(solar.observe(0.0F, L::Unknown, t));
        while (t + cycle < 16 * hour) assert(solar.observe(0.0F, L::Unknown, t += cycle));
        assert(!solar.observe(0.0F, L::Unknown, t += cycle));
    }
    {   // Mesure invalide entre deux : pas prise pour une chute brutale.
        SolarPresence solar{SolarPresenceConfig{}}; uint32_t t = 0;
        assert(solar.observe(38.0F, L::Night, t += cycle));
        assert(solar.skip());
        assert(solar.observe(0.0F, L::Night, t += cycle));
    }
    {   // Chaine complete : panneau debranche a midi -> D2C solaire en 30 s, faute 0.
        ComponentMonitor monitor(monitorConfig()); SolarPresence solar{SolarPresenceConfig{}};
        ComponentSample sample = allPresent(); uint32_t t = 0;
        sample.present[1] = solar.observe(38.0F, L::Day, t); step(monitor, sample, t);
        sample.present[1] = solar.observe(0.0F, L::Day, t += cycle);
        assert(!step(monitor, sample, t).emit);
        sample.present[1] = solar.observe(0.0F, L::Day, t += cycle);
        assert(!step(monitor, sample, t).emit);
        sample.present[1] = solar.observe(0.0F, L::Day, t += cycle);
        const ComponentReport r = step(monitor, sample, t);
        assert(r.emit && r.changed == d2cBit(D2CComponent::Solar) && d2cFault(r.faults, 1) == 0 && t == 3 * cycle);
    }
    std::cout << "PASS solaire : nuit 12 h, chute brutale, debranche la nuit, secours 16 h, trou de mesure, chaine D2C\n";
}

static int encodeCommand(char** argv) {
    D2CFrame frame; strcpy(frame.device, argv[2]);
    frame.sequence = strtoul(argv[3], nullptr, 10);
    frame.rtc = strcmp(argv[4], "-") ? strtoul(argv[4], nullptr, 10) : 0;
    frame.uptime = strtoul(argv[5], nullptr, 10);
    frame.changed = static_cast<uint8_t>(atoi(argv[6])); frame.state = static_cast<uint8_t>(atoi(argv[7]));
    frame.faults = strtoul(argv[8], nullptr, 10); frame.csq = static_cast<uint8_t>(atoi(argv[9]));
    frame.flags = static_cast<uint8_t>(atoi(argv[10]));
    const bool sign = !strcmp(argv[11], "signed");
    char sms[D2_SMS_CAPACITY];
    const D2Error error = encodeD2C(frame, sign ? testKey : nullptr, sign, hostHmac, sms);
    if (error != D2Error::Ok) { std::cout << "ERR " << d2ErrorName(error) << "\n"; return 0; }
    std::cout << "OK " << sms << "\n"; return 0;
}
static int decodeCommand(char** argv) {
    D2CFrame frame;
    const bool requireAuth = !strcmp(argv[3], "signed");
    const D2Error error = decodeD2C(argv[2], testKey, requireAuth, hostHmac, frame);
    if (error != D2Error::Ok) { std::cout << "ERR " << d2ErrorName(error) << "\n"; return 0; }
    std::cout << "OK " << frame.device << " " << frame.sequence << " " << frame.rtc << " " << frame.uptime << " "
              << unsigned(frame.changed) << " " << unsigned(frame.state) << " " << frame.faults << " "
              << unsigned(frame.csq) << " " << unsigned(frame.flags) << "\n";
    return 0;
}

int main(int argc, char** argv) {
    for (int i = 0; i < 32; ++i) testKey[i] = static_cast<uint8_t>(i);
    if (argc == 12 && !strcmp(argv[1], "encode")) return encodeCommand(argv);
    if (argc == 4 && !strcmp(argv[1], "decode")) return decodeCommand(argv);
    codecTests(); storeTests(); signalTests(); monitorTests(); solarTests();
    std::cout << "5 groupes C++ D2C PASS\n";
    return 0;
}
