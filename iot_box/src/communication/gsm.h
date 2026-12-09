#pragma once
#include "d2_codec.h"

namespace djua {
struct ModemTime {
    uint16_t year = 0;
    uint8_t month = 0, day = 0, hour = 0, minute = 0, second = 0;
    int16_t offsetMinutes = 0; // Fuseau indique par le modem, positif a l'est de UTC.
};

// Analyse pure de +CCLK (sans Arduino) et conversion du fuseau local vers UTC.
bool parseCclk(const char* line, ModemTime& out);
bool modemTimeToUtc(const ModemTime& local, ModemTime& utc);

class GsmIo {
public:
    virtual ~GsmIo() = default;
    virtual int available() = 0;
    virtual int read() = 0;
    virtual bool write(const char* data, size_t length) = 0;
};
enum class GsmState { Disabled, Backoff, Initializing, Ready, Prompt, Submitting, ClockQuery, SignalQuery };
enum class GsmResult { None, AcceptedByModem, Failed };
enum class GsmFault { None, SimNotReady, NotRegistered, CommandError, WriteError,
                      PromptTimeout, SubmitTimeout, LineTooLong, UnexpectedOk,
                      SmsUnsupported, ServiceCentreMissing };
class GsmEngine {
public:
    explicit GsmEngine(GsmIo& io, uint32_t commandTimeout = 10000,
                       uint32_t submitTimeout = 120000, uint32_t retryInterval = 30000,
                       uint32_t clockTimeout = 5000, uint32_t signalInterval = 60000)
        : io_(io), commandTimeout_(commandTimeout), submitTimeout_(submitTimeout),
          retryInterval_(retryInterval), clockTimeout_(clockTimeout), signalInterval_(signalInterval) {}
    void begin(bool configured, uint32_t now);
    void update(uint32_t now);
    bool submit(const char* receiver, const char* sms, uint32_t now);
    bool requestNetworkTimeSync(uint32_t now);
    bool requestClock(uint32_t now);
    // A appeler apres l'arbitrage du SmsScheduler : la commande reste en attente
    // tant qu'un SMS est en file ou qu'une transaction GSM est active.
    bool serviceClockRequest(uint32_t now, bool smsQueueEmpty);
    bool takeClock(ModemTime& out);
    // AT+CSQ periodique, basse priorite (memes conditions que l'horloge).
    // Un ERROR ou un timeout ne met jamais le moteur en defaut.
    bool serviceSignalQuery(uint32_t now, bool smsQueueEmpty);
    // Derniere valeur 0..31 si plus recente que maxAge, sinon 99 (inconnu).
    uint8_t signalQuality(uint32_t now, uint32_t maxAge) const;
    bool ready() const { return state_ == GsmState::Ready; }
    bool registered() const { return registered_; }
    bool lteRegistered() const { return lteRegistered_; }
    bool smsConfigured() const { return smsSupported_ && serviceCentre_; }
    int errorCode() const { return errorCode_; }
    bool configured() const { return state_ != GsmState::Disabled; }
    bool busy() const { return state_ == GsmState::Prompt || state_ == GsmState::Submitting; }
    GsmResult takeResult();
    GsmState state() const { return state_; }
    GsmFault fault() const { return fault_; }
private:
    void startCommand(uint32_t now);
    void line(uint32_t now);
    void fail(uint32_t now, GsmFault fault);
    void finishClockCommand(uint32_t now);
    void finishSignalQuery();
    GsmIo& io_;
    GsmState state_ = GsmState::Disabled;
    GsmResult result_ = GsmResult::None;
    uint32_t since_ = 0, lastCheck_ = 0;
    uint32_t commandTimeout_, submitTimeout_, retryInterval_, clockTimeout_, signalInterval_;
    uint32_t signalQueriedAt_ = 0, signalAt_ = 0;
    bool signalQueried_ = false, signalKnown_ = false;
    uint8_t signal_ = 99;
    GsmFault fault_ = GsmFault::None;
    bool lteRegistered_ = false, csRegistered_ = false;
    bool smsSupported_ = false, serviceCentre_ = false;
    int errorCode_ = -1;
    uint8_t step_ = 0;
    bool simReady_ = false, registered_ = false, sawCmgs_ = false, polling_ = false;
    bool networkTimeSyncRequested_ = false, networkTimeSyncAttempted_ = false;
    bool clockRequested_ = false, clockQueryForTime_ = false, clockAvailable_ = false;
    ModemTime clockResult_{};
    char line_[192] = {}, payload_[D2_SMS_CAPACITY] = {};
    size_t used_ = 0;
};
}
