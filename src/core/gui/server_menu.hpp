#pragma once

// The Java servers of a menu's Multiplayer screen: the list on the card, and the screen
// that adds, changes and deletes one. The menu turns `Press` into screens.

#include "core/gui/menu_rows.hpp"
#include "core/io/file_system.hpp"
#include "core/net/server_list.hpp"

#include <string>
#include <vector>

namespace mc::gui {

// The ids of its rows. The menu's own have to stay clear of 1320 to 1339.
namespace server_row {
enum : int {
    kSrvName = 1320,
    kSrvAddress,
    kSrvPort,
    kSrvDone,
    kSrvDelete,
    kSrvBack,
};
}  // namespace server_row

class ServerMenu {
public:
    void init(io::FileSystem& fs) { fs_ = &fs; }
    void refresh();
    const std::vector<net::ServerEntry>& servers() const { return servers_; }

    void add();
    void edit(int index);
    bool adding() const { return index_ < 0; }
    const net::ServerEntry& edited() const { return edited_; }

    // One row for each server, numbered from `firstId`.
    void listRows(std::vector<MenuRow>* out, int firstId, u8 group, bool enabled) const;
    void editRows(std::vector<MenuRow>* out) const;
    static std::string explain(int id);

    enum class Press { NotMine, None, TypeName, TypeAddress, TypePort, Leave };
    // `step` is -1 or 1 for left and right, 0 for a press. A list that could not be
    // written says so in `problem`.
    Press press(int id, int step, std::string* problem);

    void setName(const std::string& typed);
    // Takes `host:port` apart; a bare host keeps the port that is set.
    void setAddress(const std::string& typed);
    void setPort(const std::string& typed);

private:
    void write(std::string* problem);

    io::FileSystem* fs_ = nullptr;
    std::vector<net::ServerEntry> servers_;
    // A copy, so that leaving without Done changes nothing.
    net::ServerEntry edited_;
    int index_ = -1;  // where it is in the list, -1 for a new one
};

}  // namespace mc::gui
