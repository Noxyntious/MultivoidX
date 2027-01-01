// bootstrap/other_multivoid.cpp -- see bootstrap/other_multivoid.h. English only: no setting, so no language, is read yet.

#include "bootstrap/other_multivoid.h"

#include "bootstrap/refuse_dialog.h"
#include "coop/mod_data/place_import.h"
#include "coop/mod_data/place_rules.h"
#include "coop/mod_environment/mod_environment.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <optional>
#include <string>
#include <vector>

namespace bootstrap::other_multivoid {
namespace {

namespace PI = coop::place_import;

std::wstring Line(const std::string& utf8) {
    return L"  - " + coop::text::FromUtf8Lossy(utf8.data(), utf8.size()) + L"\n";
}

// The folders' own names: the same package can lie there twice.
void CloseOver(const std::wstring& names) {
    const int answer = AskDialog(
        L"MultivoidX -- another Multivoid is switched on",
        L"MultivoidX cannot run together with another Multivoid, and this one is switched on too:\n\n" + names +
            L"\nClose the game, switch one of them off in your mod manager, then start the game again.\n\n"
            L"Do not uninstall the other one yet: your player key and settings may be in its folder. Once it is switched "
            L"off, MultivoidX offers to copy them.",
        MB_OK, L"Close game");
    if (answer == 0) return;  // nobody could be asked: this mod only stands down, as it does for an old install
    UE_LOGI("other_multivoid: the player closes the game");
    ue_wrap::log::Flush();
    ::TerminateProcess(::GetCurrentProcess(), 0);  // the game has not begun, so there is nothing of it to save
}

std::wstring Question(const PI::Found& found) {
    std::wstring body = L"Your files from Multivoid are still on this PC:\n\n";
    if (found.key) body += L"  - your player key: servers know you, and keep your items, by it\n";
    if (found.settings) body += L"  - your settings\n";
    if (found.servers) body += L"  - the servers you host, with their bans and rights\n";
    if (found.guests) body += L"  - what your guests carried in the worlds you host\n";
    if (!found.key && !found.settings && !found.servers && !found.guests) body += L"  - your skins and lists\n";
    return body + L"\nCopy them to MultivoidX?\n\nNo starts MultivoidX as a new player. Multivoid keeps its own files either "
                  L"way.";
}

void Offer(const PI::Found& found) {
    if (!found.half &&
        AskDialog(L"MultivoidX -- bring your Multivoid files?", Question(found), MB_YESNO) != IDYES) {
        UE_LOGI("other_multivoid: the files in %s stay there alone", coop::place_rules::ForLog(found.folder).c_str());
        return;
    }
    std::wstring failed;
    while (!PI::Bring(found, failed)) {
        UE_LOGW("other_multivoid: the files were not copied (%s)", coop::place_rules::ForLog(failed).c_str());
        if (AskDialog(L"MultivoidX -- the files were not copied",
                      L"Your Multivoid files could not be copied. This stopped it:\n\n  " + failed +
                          L"\n\nNothing was changed. Cancel starts MultivoidX as a new player.",
                      MB_RETRYCANCEL) != IDRETRY)
            return;
    }
}

}  // namespace

bool MayStart() {
    std::wstring on;
    std::vector<std::wstring> off;
    for (const coop::mod_environment::Sibling& s : coop::mod_environment::Siblings(coop::mod_environment::InstallRoots())) {
        UE_LOGI("other_multivoid: [%s] is switched %s", ue_wrap::log::Text(s.shown).c_str(), s.on ? "on" : "off");
        if (s.on) on += Line(s.shown);
        else off.push_back(s.folder);
    }
    if (!on.empty()) {
        UE_LOGE("other_multivoid: REFUSE reason=another-multivoid-on");
        CloseOver(on);
        return false;
    }
    if (const std::optional<PI::Found> found = PI::Look(off)) Offer(*found);
    return true;
}

}  // namespace bootstrap::other_multivoid
