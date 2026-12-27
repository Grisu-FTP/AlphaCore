#include "core/play/online_lobby.hpp"

#include "core/net/ac_identity.hpp"
#include "core/net/server_list.hpp"

#include <utility>

namespace mc::play {

namespace {

// How long after a failure the online status is tried again. Nobody is watching it.
constexpr u32 kStatusRetryMs = 60000;

}  // namespace

void OnlineLobby::init(OnlinePlatform& platform, io::FileSystem& fs,
                       settings::GameSettings* settings, LoginName loginName)
{
    platform_ = &platform;
    fs_ = &fs;
    settings_ = settings;
    loginName_ = loginName;
    if (settings_ != nullptr) {
        accountHandle_ = settings_->accountHandle;
        accountLabel_ = settings_->accountName;
    }
}

// ---------------------------------------------------------------------------
// The login.

void OnlineLobby::startLogin(bool hosting)
{
    if (online_ == nullptr) {
        online_ = std::make_unique<Online>(*platform_);
    }
    const std::string url = settings_ != nullptr && !settings_->serverUrl.empty()
                                ? settings_->serverUrl
                                : std::string(net::ac::kDefaultServerUrl);
    // **`hosting` decides how peers are numbered**, so it is given at `start` rather than
    // after: a host hands out node 2 upwards and a guest only ever talks to node 1.
    // A login that is already up for the other end is replaced, unless a session has it.
    if (!live_ && host_ == nullptr && guest_ == nullptr && !online_->numbersFor(hosting)) {
        online_->stop();
        spent_ = false;
    }
    online_->start(url, hosting);
    online_->setHosting(hosting);
    message_.clear();
}

void OnlineLobby::stopLogin()
{
    if (online_ == nullptr || live_) {
        return;
    }
    online_->stop();
    online_.reset();
    message_.clear();
    spent_ = false;
}

void OnlineLobby::keepStatus(bool wanted, u32 nowMs)
{
    if (live_ || share_ != nullptr) {
        return;
    }
    // **Stopping would wait for the lookup**, which can be seconds, so it is let finish.
    if (online_ != nullptr && online_->stage() == Online::Stage::Resolving) {
        return;
    }
    wanted = wanted && (linked() || linkAsked_) && status() == settings::OnlineStatus::Show;
    if (!wanted || spent_) {
        stopLogin();
    }
    if (!wanted) {
        statusFailed_ = false;
        return;
    }
    if (online_ != nullptr && online_->stage() == Online::Stage::Failed) {
        if (!statusFailed_) {
            statusFailed_ = true;
            statusFailedAtMs_ = nowMs;
        }
        if (nowMs - statusFailedAtMs_ < kStatusRetryMs) {
            return;
        }
    } else if (online_ != nullptr) {
        statusFailed_ = false;
        return;
    }
    statusFailed_ = false;
    startLogin(false);
}

void OnlineLobby::notePlayingAlone(u32 nowMs)
{
    if (online_ != nullptr && online_->ready() && !live_ && showsStatus()) {
        online_->notePlaying(nowMs, net::BesideList());
    }
}

void OnlineLobby::rememberAccount(const std::string& handle, const std::string& label)
{
    if (handle == accountHandle_ && label == accountLabel_) {
        return;
    }
    accountHandle_ = handle;
    accountLabel_ = label;
    if (settings_ != nullptr) {
        settings_->accountHandle = handle;
        settings_->accountName = label;
        accountChanged_ = true;
    }
}

bool OnlineLobby::takeAccountChanged()
{
    return std::exchange(accountChanged_, false);
}

std::string OnlineLobby::username() const
{
    if (online_ != nullptr && online_->ready() && !online_->client().displayName().empty()) {
        return net::usernameFrom(online_->client().displayName(), net::kMaxDisplayNameChars);
    }
    if (loginNameKept_.empty() && loginName_ != nullptr) {
        loginNameKept_ = loginName_();
    }
    return loginNameKept_;
}

bool OnlineLobby::setServerUrl(const std::string& text)
{
    // Empty puts the row back on the server this build is built around.
    const std::string url = text.empty() ? std::string(net::ac::kDefaultServerUrl) : text;
    net::ac::ServerAddress parsed;
    if (!net::ac::parseServerUrl(url, &parsed)) {
        message_ = "That is not an address.";
        return false;
    }
    if (settings_ == nullptr) {
        return false;
    }
    settings_->serverUrl = url;
    // A different server is a different account and a different identity binding.
    rememberAccount(std::string(), std::string());
    linkAsked_ = false;
    stopLogin();
    startLogin(false);
    return true;
}

void OnlineLobby::toggleLink()
{
    if (online_ == nullptr || !online_->ready()) {
        message_ = online_ != nullptr && !online_->message().empty()
                       ? online_->message()
                       : std::string("Not connected to the server yet.");
        return;
    }
    if (linked()) {
        online_->client().unlink();
        message_ = "Unlinking...";
    } else {
        online_->client().requestLinkCode();
        linkAsked_ = spent_ = true;
        message_ = "Asking for a code...";
    }
}

std::string OnlineLobby::statusText() const
{
    if (online_ == nullptr) {
        return "Not connected";
    }
    switch (online_->stage()) {
    case Online::Stage::Off:
        break;
    case Online::Stage::Resolving:
        return "Looking up...";
    case Online::Stage::WaitingForAddress:
        return "Waiting for the network...";
    case Online::Stage::Connecting:
        return "Connecting...";
    case Online::Stage::Ready:
        return "Connected";
    case Online::Stage::Failed:
        return "Failed";
    }
    return "Not connected";
}

std::string OnlineLobby::accountText() const
{
    if (!linked()) {
        return "Not linked";
    }
    return accountLabel_.empty() ? accountHandle_ : accountLabel_;
}

std::string OnlineLobby::linkCode() const
{
    return online_ != nullptr ? online_->client().linkCode() : std::string();
}

// ---------------------------------------------------------------------------
// The session.

void OnlineLobby::wantHost(const std::string& worldName)
{
    worldName_ = worldName;
    joinCode_.clear();
    hosting_ = true;
}

bool OnlineLobby::wantJoin(const std::string& typed)
{
    // The alphabet the server issues, folded up: a player reading a code off a screen
    // types it however it looks to them.
    std::string code;
    for (const char c : typed) {
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
            code.push_back(c);
        } else if (c >= 'a' && c <= 'z') {
            code.push_back(char(c - 'a' + 'A'));
        }
    }
    if (code.empty()) {
        message_ = "That is not a join code.";
        return false;
    }
    joinCode_ = code;
    hosting_ = false;
    return true;
}

void OnlineLobby::wantDirectJoin()
{
    joinCode_.clear();
    hosting_ = false;
}

std::string OnlineLobby::joinCode() const
{
    const std::string code = online_ != nullptr ? online_->client().joinCode() : std::string();
    return code.empty() ? joinCode_ : code;
}

std::unique_ptr<HostPlay> OnlineLobby::takeHost()
{
    live_ = host_ != nullptr;
    return std::move(host_);
}

std::unique_ptr<GuestPlay> OnlineLobby::takeGuest()
{
    live_ = guest_ != nullptr;
    return std::move(guest_);
}

void OnlineLobby::leaveSession()
{
    // **The session above the link first.** Both of these put a Bye on the wire for
    // whoever is still there; `closeSession` only withdraws the directory entry, which a
    // host has even when nobody ever joined.
    if (host_ != nullptr) {
        host_->close("the host left the session");
        host_.reset();
    }
    if (guest_ != nullptr) {
        guest_->leave("left the session");
        guest_.reset();
    }
    if (online_ != nullptr && online_->ready() && asked_) {
        online_->client().closeSession();
    }
    asked_ = false;
    hosting_ = false;
    direct_ = false;
    live_ = false;
    joinCode_.clear();
}

// The login's own stages first -- there is no session to talk about until this console
// has one -- and then the session's.
std::string OnlineLobby::sessionText() const
{
    if (online_ == nullptr) {
        return "Not connected";
    }
    if (!online_->ready()) {
        return statusText();
    }
    if (hosting_) {
        return online_->client().joinCode().empty() ? "Opening the session..."
                                                    : "Waiting for a player";
    }
    return asked_ ? "Joining..." : "Asking to join...";
}

// The punch, which is the part that either works or does not.
std::string OnlineLobby::peerText() const
{
    if (online_ == nullptr || !online_->ready()) {
        return "-";
    }
    const Online& online = *online_;
    const net::ac::Connection& connection = online.connection();
    if (connection.connected()) {
        return connection.relayed(1) ? "Connected (relayed)" : "Connected";
    }
    return connection.punching() ? "Connecting..." : "Waiting";
}

// ---------------------------------------------------------------------------
// A world on its way through the server.

void OnlineLobby::exportWorld(const std::string& worldDir, const std::string& worldName)
{
    share_ = std::make_unique<OnlineShare>(*fs_);
    share_->exportWorld(worldDir, worldName);
    shareLeaving_ = false;
    shareError_.clear();
}

void OnlineLobby::importWorld(const std::string& savesDir, const std::string& name,
                              const std::string& code)
{
    share_ = std::make_unique<OnlineShare>(*fs_);
    share_->importWorld(savesDir, name, code);
    shareLeaving_ = false;
    shareError_.clear();
}

std::string OnlineLobby::transferText() const
{
    if (share_ == nullptr) {
        return "-";
    }
    if (shareLeaving_) {
        return share_->stage() == net::share::Stage::Shared ? "Withdrawing the world..."
                                                            : "Stopping...";
    }
    if (!shareError_.empty()) {
        return shareError_;
    }
    if (!share_->started()) {
        // **The server's own words when the login is what failed**, not `statusText`'s
        // bare "Failed": the Status row is the only place for them here.
        if (online_ != nullptr && online_->stage() == Online::Stage::Failed
            && !online_->message().empty()) {
            return online_->message();
        }
        return statusText();
    }
    switch (share_->stage()) {
    case net::share::Stage::Connecting:
    case net::share::Stage::Asking:
        return share_->exporting() ? "Asking the server for a code..."
                                   : "Looking for that code...";
    case net::share::Stage::Sending:
        return "Uploading. They can start downloading now.";
    case net::share::Stage::Receiving:
        return "Downloading...";
    case net::share::Stage::Finishing:
        return share_->exporting() ? "Waiting for the server to confirm..."
                                   : "Checking the world...";
    case net::share::Stage::Shared:
        if (online_ != nullptr && share_->loginChanged(*online_)) {
            return "No longer shared: the connection to the server was lost.";
        }
        return "Shared. Keep this screen open while they download.";
    case net::share::Stage::Done:
        return "Imported.";
    case net::share::Stage::Stopped:
        return "No longer shared.";
    case net::share::Stage::Failed:
        return share_->error();
    }
    return std::string();
}

bool OnlineLobby::transferClosable() const
{
    return share_ == nullptr || share_->finished() || !shareError_.empty()
           || (online_ != nullptr && online_->stage() == Online::Stage::Failed);
}

std::string OnlineLobby::transferAction() const
{
    if (share_ != nullptr && share_->stage() == net::share::Stage::Shared) {
        return "Withdraw";
    }
    return transferClosable() ? "Done" : "Cancel";
}

// **A live share ends on this and nothing presses it by accident**: withdrawing takes the
// world away from whoever is half way through downloading it.
bool OnlineLobby::pressTransfer()
{
    if (share_ == nullptr) {
        return true;
    }
    if (share_->stage() == net::share::Stage::Shared) {
        if (online_ != nullptr) {
            share_->withdraw(*online_);
        }
        shareLeaving_ = true;
        return false;
    }
    if (transferClosable()) {
        return true;
    }
    share_->cancel();
    shareLeaving_ = true;
    return false;
}

OnlineLobby::ShareEnd OnlineLobby::endShare()
{
    const ShareEnd end = exporting() ? ShareEnd::Exported
                         : share_ == nullptr || share_->stage() == net::share::Stage::Done
                             ? ShareEnd::Imported
                             : ShareEnd::NotImported;
    share_.reset();
    shareLeaving_ = false;
    shareError_.clear();
    stopLogin();
    return end;
}

// ---------------------------------------------------------------------------
// Every frame.

void OnlineLobby::pumpEvents()
{
    for (net::ac::Event event = online_->takeEvent(); event != net::ac::Event::None;
         event = online_->takeEvent()) {
        switch (event) {
        case net::ac::Event::LinkCodeIssued:
            message_ = "Type this code on the website.";
            break;
        case net::ac::Event::LoggedIn:
        case net::ac::Event::Unlinked:
            message_.clear();
            break;
        case net::ac::Event::Refused:
            message_ = online_->message();
            break;
        default:
            break;
        }
    }
}

OnlineLobby::Event OnlineLobby::pump(u32 nowMs, bool arranging)
{
    if (online_ == nullptr) {
        return Event::None;
    }
    // Before the login lands, so that hiding is the first thing said over it. A session
    // that is taken for a world keeps the answer it had here.
    const bool playing = live_ || host_ != nullptr || guest_ != nullptr;
    online_->client().setShown(status() == settings::OnlineStatus::Show
                               || (status() == settings::OnlineStatus::PlayingOnline && playing));
    online_->pump(nowMs);
    pumpEvents();
    if (message_.empty() && status() == settings::OnlineStatus::Hidden
        && online_->client().cannotHide()) {
        message_ = "This server cannot hide you from your friends.";
    }

    if (arranging && online_->ready()) {
        // **Asked for once, and only once the server has said hello**: neither a host's
        // code nor a guest's introduction can be requested before the login is Ready.
        if (!asked_) {
            if (hosting_) {
                // The public list names its hosts, so one who hides is not in it. The code
                // works all the same.
                const bool unlisted = status() == settings::OnlineStatus::Hidden;
                online_->client().hostSession(worldName_, u8(net::link::kMaxGuests + 1),
                                              unlisted);
            } else if (!joinCode_.empty()) {
                online_->client().joinByCode(joinCode_);
            }
            asked_ = spent_ = true;
        }
        // **A host opens its lobby as soon as it is logged in, not when somebody
        // arrives**: the session has to exist before a guest can be welcomed into it, and
        // the world has to be startable while nobody is there yet.
        if (hosting_ && host_ == nullptr) {
            openHost(online_->link());
            direct_ = false;
        }
    }
    // **A guest waits for the punch**: its Hello has to go to a peer, and there is none
    // until the two consoles have found each other.
    if (arranging && !hosting_ && guest_ == nullptr && online_->connection().connected()) {
        joinGuest(online_->link());
        direct_ = false;
    }
    if (!direct_) {
        const Event event = pumpSession(&message_);
        if (event != Event::None) {
            return event;
        }
    }

    // Remembered rather than read from the client every frame: see `accountHandle_`.
    if (online_->ready()) {
        rememberAccount(online_->client().accountHandle(), online_->client().displayName());
        linkAsked_ = linkAsked_ && spent_;  // a login since the code has the answer
    }

    if (share_ == nullptr) {
        return Event::None;
    }
    share_->pump();
    // The job starts on the frame the login lands: the token it proves itself with is
    // the login's.
    if (!share_->started() && !shareLeaving_ && shareError_.empty() && online_->ready()) {
        share_->start(*online_, &shareError_);
    }
    // **Leaving waits for the worker**, a tenth of a second for a cancel and a round trip
    // for a withdrawal.
    return shareLeaving_ && !share_->busy() ? Event::ShareOver : Event::None;
}

void OnlineLobby::openHost(SessionLink& link)
{
    // **A lobby, not a world.** The seed is not known until level.dat has been read, so
    // guests are welcomed and listed now and the Login that carries the world follows
    // when Start World opens it. See `HostPlay::openLobby`.
    net::link::GeneratorId world;
    world.version = net::link::generatorVersion();
    host_ = std::make_unique<HostPlay>();
    host_->openLobby(link, worldName_, username(), world);
    direct_ = true;
}

void OnlineLobby::joinGuest(SessionLink& link)
{
    guest_ = std::make_unique<GuestPlay>();
    guest_->joinOnline(link, username());
    direct_ = true;
}

OnlineLobby::Event OnlineLobby::pumpDirect(std::string* line)
{
    return direct_ ? pumpSession(line) : Event::None;
}

OnlineLobby::Event OnlineLobby::pumpSession(std::string* line)
{
    if (host_ != nullptr) {
        host_->pumpLobby();
    }
    if (guest_ == nullptr) {
        return Event::None;
    }
    guest_->pumpLobby();
    for (const std::string& said : guest_->lines()) {
        *line = said;
    }
    guest_->clearLines();
    if (!guest_->finished()) {
        return Event::None;
    }
    endedReason_ = guest_->reason();
    return Event::SessionEnded;
}

}  // namespace mc::play
