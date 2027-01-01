// coop/radio_songs/song_folder.cpp -- see song_folder.h.

#include "song_folder.h"

#include "coop/net/sha256.h"
#include "ue_wrap/world/media_device.h"  // TrackId

#include <algorithm>
#include <fstream>
#include <system_error>

namespace coop::radio_songs {
namespace {

namespace fs = std::filesystem;

bool IsMp3Name(const std::wstring& name) {
    static constexpr wchar_t kEnd[] = L".mp3";
    constexpr size_t n = 4;
    if (name.size() <= n) return false;
    for (size_t i = 0; i < n; ++i) {
        const wchar_t c = name[name.size() - n + i];
        if ((c >= L'A' && c <= L'Z' ? static_cast<wchar_t>(c + (L'a' - L'A')) : c) != kEnd[i]) return false;
    }
    return true;
}

}  // namespace

std::vector<Listed> ListSongs(const fs::path& folder) {
    std::vector<Listed> out;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        Listed song;
        song.file = it->path().filename().wstring();
        std::error_code one;  // a file that went while the folder was read is left out, and the walk goes on
        if (!IsMp3Name(song.file) || !it->is_regular_file(one) || one) continue;
        song.bytes = it->file_size(one);
        if (one) continue;
        song.written = static_cast<int64_t>(it->last_write_time(one).time_since_epoch().count());
        if (one) continue;
        song.track = ue_wrap::media_device::TrackId(L"/radio/" + song.file);
        out.push_back(std::move(song));
    }
    std::sort(out.begin(), out.end(), [](const Listed& a, const Listed& b) { return a.file < b.file; });
    return out;
}

bool ReadSong(const fs::path& file, uint64_t bytes, std::vector<uint8_t>& out, Id& id) {
    if (bytes == 0 || bytes > kSongMaxBytes) return false;
    std::ifstream in(file, std::ios::binary);
    if (!in) return false;
    out.resize(static_cast<size_t>(bytes));
    in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(bytes));
    if (static_cast<uint64_t>(in.gcount()) != bytes || in.peek() != std::ifstream::traits_type::eof()) return false;
    return coop::net::Sha256(out.data(), out.size(), id.data());
}

}  // namespace coop::radio_songs
