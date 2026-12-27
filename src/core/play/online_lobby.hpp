#pragma once

// The online half of a menu: the AlphaComputer login, the session arranged over it
// from either end, and a world on its way through the server. The menu owns one,
// pumps it every frame and turns what it answers into screens; the texts its rows
// show are made here, so that both consoles say the same.
//
// **Nothing here exists until a screen asks for it.** `startLogin` is the press that
// opens an online screen. A player who never presses one never opens a socket, never
// resolves a name and never waits. The one exception is a console on an account, whose
// port may keep a login up for its online status: `keepStatus`.
//
// A port with a road of its own to another console (the Switch's local wireless) runs
// the same two sessions over that link: `openHost` and `joinGuest` with the link, and
// `pumpDirect` in place of `pump`.

#include "core/io/file_system.hpp"
#include "core/play/guest_play.hpp"
#include "core/play/host_play.hpp"
#include "core/play/online.hpp"
#include "core/play/online_share.hpp"
#include "core/settings/settings_file.hpp"
#include "core/util/types.hpp"

#include <memory>
#include <string>

namespace mc::play {

class OnlineLobby {
public:
    // The console's own name for its player, asked for once and kept.
    using LoginName = std::string (*)();

    void init(OnlinePlatform& platform, io::FileSystem& fs, settings::GameSettings* settings,
              LoginName loginName);

    // ---- The login ----------------------------------------------------------

    void startLogin(bool hosting);
    // Not while a world is being played over it (`live`): `HostPlay` and `GuestPlay`
    // borrow the link, and the world opens by leaving the lobby's screen.
    void stopLogin();
    // **The online status: a login with no screen of its own.** For every frame in which
    // no online screen is up. While `wanted`, and only for a console that is on an
    // account and whose player lets it show (`showsStatus`), it starts the login, and starts it again a while after it failed;
    // otherwise it lets the login go. It never waits.
    void keepStatus(bool wanted, u32 nowMs);
    // The player is in a singleplayer world that says so; every frame.
    void notePlayingAlone(u32 nowMs);
    // The account the settings remember has changed, and they want saving. Cleared by
    // the read.
    bool takeAccountChanged();
    // Null while there is no login.
    Online* online() { return online_.get(); }
    const Online* online() const { return online_.get(); }

    // The AlphaComputer display name while logged in, which is what other consoles are
    // shown; the console's own name otherwise.
    std::string username() const;
    // Another server, or the default one for an empty line. False with `message` set
    // when it is no address; true when the settings changed and want saving. The login
    // is started again and what was known of the account goes.
    bool setServerUrl(const std::string& text);
    // The Profile screen's Link row: asks for a code, or takes the console off its account.
    void toggleLink();

    bool linked() const { return !accountHandle_.empty(); }
    // On an account, and friends may see it outside a session as well.
    bool showsStatus() const { return linked() && status() == settings::OnlineStatus::Show; }
    std::string statusText() const;
    std::string accountText() const;
    // The code to type into the website, empty without one.
    std::string linkCode() const;
    // A line for the online screens, until the login ends.
    const std::string& message() const { return message_; }

    // ---- The session --------------------------------------------------------

    void wantHost(const std::string& worldName);
    // A join code as it was typed. False with `message` set when nothing of it is one.
    bool wantJoin(const std::string& typed);
    // Over a road without codes.
    void wantDirectJoin();
    bool hosting() const { return hosting_; }
    const std::string& worldName() const { return worldName_; }
    // The code of the session: the server's for a host, the typed one for a guest.
    // Empty before there is one.
    std::string joinCode() const;
    // The next lobby asks the server again.
    void forgetRequest() { asked_ = false; }

    HostPlay* host() { return host_.get(); }
    const HostPlay* host() const { return host_.get(); }
    GuestPlay* guest() { return guest_.get(); }
    const GuestPlay* guest() const { return guest_.get(); }
    // The host's Login has arrived, so there is a world to be in.
    bool guestReady() const { return guest_ != nullptr && guest_->ready(); }

    // The session, handed to whoever runs the world. Taking one pins the login until
    // `leaveSession`.
    std::unique_ptr<HostPlay> takeHost();
    std::unique_ptr<GuestPlay> takeGuest();
    bool live() const { return live_; }

    // Says goodbye and forgets the session. The link under it must still be up.
    void leaveSession();

    std::string sessionText() const;
    std::string peerText() const;

    // ---- A world on its way through the server ------------------------------

    void exportWorld(const std::string& worldDir, const std::string& worldName);
    // `code` cleaned by `net::share::cleanCode`.
    void importWorld(const std::string& savesDir, const std::string& name,
                     const std::string& code);
    OnlineShare* share() { return share_.get(); }
    const OnlineShare* share() const { return share_.get(); }
    bool exporting() const { return share_ != nullptr && share_->exporting(); }
    // Waiting for the worker to finish a cancel or a withdrawal.
    bool shareLeaving() const { return shareLeaving_; }
    std::string transferText() const;
    std::string transferAction() const;  // "Withdraw", "Done" or "Cancel"
    bool transferClosable() const;
    // The Transfer screen's one button. True when the screen is over: `endShare`.
    bool pressTransfer();
    enum class ShareEnd { Imported, NotImported, Exported };
    // Lets the job and its login go. Nothing is running by now, so it does not block.
    ShareEnd endShare();

    // ---- Every frame --------------------------------------------------------

    enum class Event {
        None,
        SessionEnded,  // the host left or turned this console away: `endedReason`
        ShareOver,     // the worker has stopped: `endShare`
    };
    // `arranging`: the lobby's screen is up, for a session over this login.
    Event pump(u32 nowMs, bool arranging);
    const std::string& endedReason() const { return endedReason_; }

    void openHost(SessionLink& link);
    void joinGuest(SessionLink& link);
    // The two sessions over the link they were opened on with the calls above, where
    // that is not the login. `line` takes what the host said last.
    Event pumpDirect(std::string* line);

private:
    settings::OnlineStatus status() const
    {
        return settings_ != nullptr ? settings_->onlineStatus : settings::OnlineStatus::Show;
    }
    void rememberAccount(const std::string& handle, const std::string& label);
    Event pumpSession(std::string* line);
    void pumpEvents();

    OnlinePlatform* platform_ = nullptr;
    io::FileSystem* fs_ = nullptr;
    settings::GameSettings* settings_ = nullptr;
    LoginName loginName_ = nullptr;
    mutable std::string loginNameKept_;

    // Before the two sessions, which borrow it.
    std::unique_ptr<Online> online_;
    std::string message_;
    // The last account the login saw, so a row still says who this console is after
    // the socket has been let go.
    // Kept in the settings too, which is how the next start knows there is an account.
    std::string accountHandle_, accountLabel_;
    bool accountChanged_ = false;
    // A code was asked for. The server says who the console became at the next login.
    bool linkAsked_ = false;
    // This login has had a session or asked for a link code: the status takes a new one.
    bool spent_ = false;
    bool statusFailed_ = false;
    u32 statusFailedAtMs_ = 0;

    std::unique_ptr<HostPlay> host_;
    std::unique_ptr<GuestPlay> guest_;
    bool hosting_ = false;
    bool asked_ = false;   // the server has been asked for the session
    bool live_ = false;    // a world is being played over it
    bool direct_ = false;  // the session runs over a link of the port's
    std::string worldName_;
    std::string joinCode_;
    std::string endedReason_;

    std::unique_ptr<OnlineShare> share_;
    bool shareLeaving_ = false;
    std::string shareError_;  // the job could not start at all
};

}  // namespace mc::play
