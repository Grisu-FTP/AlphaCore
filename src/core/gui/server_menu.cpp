#include "core/gui/server_menu.hpp"

#include <algorithm>
#include <utility>

namespace mc::gui {

using namespace server_row;

void ServerMenu::refresh()
{
    servers_.clear();
    // An absent list is the ordinary first-run case, not an error.
    net::loadServerList(*fs_, net::kServerListPath, &servers_);
}

void ServerMenu::add()
{
    index_ = -1;
    edited_ = net::ServerEntry{};
    edited_.name = "Server";
}

void ServerMenu::edit(int index)
{
    index_ = index;
    edited_ = servers_[usize(index)];
}

void ServerMenu::listRows(std::vector<MenuRow>* out, int firstId, u8 group, bool enabled) const
{
    for (usize i = 0; i < servers_.size(); ++i) {
        // **The port only when it is not 25565.** ":25565" on every line says nothing and
        // costs the host name the width it needs: 3DAlpha's rule.
        const net::ServerEntry& entry = servers_[i];
        std::string address = entry.address;
        if (entry.port != net::kDefaultPort) {
            address += ":" + std::to_string(unsigned(entry.port));
        }
        out->push_back(
            MenuRow{firstId + int(i), entry.name, std::move(address), enabled, group, true});
    }
}

void ServerMenu::editRows(std::vector<MenuRow>* out) const
{
    const bool addressed = !edited_.address.empty();
    out->push_back(MenuRow{kSrvName, "Name", edited_.name});
    out->push_back(
        MenuRow{kSrvAddress, "Address", addressed ? edited_.address : std::string("(none)")});
    out->push_back(MenuRow{kSrvPort, "Port", std::to_string(unsigned(edited_.port))});
    out->push_back(MenuRow{kSrvDone, "Done", std::string(), addressed, 1});
    out->push_back(MenuRow{kSrvDelete, "Delete Server", std::string(), !adding(), 1});
    out->push_back(MenuRow{kSrvBack, "Cancel", std::string(), true, 2});
}

std::string ServerMenu::explain(int id)
{
    switch (id) {
    case kSrvName:
        return "What this server is called in the list.";
    case kSrvAddress:
        return "The host name or IP of the server.\n\xC2\xA7\x37"
               "A :port on the end is split off into the row below.";
    case kSrvPort:
        return "25565 unless the server was started on another.\n\xC2\xA7\x37"
               "A types one; left and right step by one.";
    case kSrvDone:
        return "Writes the row to alpha/servers.txt.";
    case kSrvDelete:
        return "Takes this server out of the list.";
    default:
        return std::string();
    }
}

ServerMenu::Press ServerMenu::press(int id, int step, std::string* problem)
{
    switch (id) {
    case kSrvName:
        return Press::TypeName;
    case kSrvAddress:
        return Press::TypeAddress;
    case kSrvPort:
        if (step == 0) {
            return Press::TypePort;
        }
        edited_.port = u16(std::max(1, std::min(int(edited_.port) + step, 65535)));
        return Press::None;
    case kSrvDone:
        if (!edited_.address.empty()) {
            if (edited_.name.empty()) {
                edited_.name = edited_.address;
            }
            if (index_ >= 0 && usize(index_) < servers_.size()) {
                servers_[usize(index_)] = edited_;
            } else {
                servers_.push_back(edited_);
            }
            write(problem);
        }
        index_ = -1;
        return Press::Leave;
    case kSrvDelete:
        if (index_ >= 0 && usize(index_) < servers_.size()) {
            servers_.erase(servers_.begin() + index_);
            write(problem);
        }
        index_ = -1;
        return Press::Leave;
    case kSrvBack:
        return Press::Leave;
    default:
        return Press::NotMine;
    }
}

void ServerMenu::write(std::string* problem)
{
    if (!net::saveServerList(*fs_, net::kServerListPath, servers_)) {
        *problem = "The server list could not be written to the card.";
    }
}

void ServerMenu::setName(const std::string& typed)
{
    if (!typed.empty()) {
        edited_.name = typed;
    }
}

void ServerMenu::setAddress(const std::string& typed)
{
    // An address is usually written down with its port on the end.
    std::string host;
    u16 port = edited_.port;
    if (net::parseAddress(typed, &host, &port, edited_.port)) {
        edited_.address = host;
        edited_.port = port;
    }
}

void ServerMenu::setPort(const std::string& typed)
{
    net::parsePort(typed, &edited_.port);
}

}  // namespace mc::gui
