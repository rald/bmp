#define NOMINMAX
#include <windows.h>
#include <mmsystem.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <conio.h>
#include <iostream>
#include <random>
#include <string>
#include <vector>

struct Track {
    std::wstring title;
    std::wstring path;
};

static std::wstring g_status_file;
static std::atomic<bool> g_quit(false);

static std::wstring trim_ws(const std::wstring& s) {
    size_t start = s.find_first_not_of(L" \t\r\n");
    if (start == std::wstring::npos) return L"";
    size_t end = s.find_last_not_of(L" \t\r\n");
    return s.substr(start, end - start + 1);
}

static std::wstring decode_line(const std::string& s) {
    if (s.empty()) return L"";
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    UINT cp = (len > 0) ? CP_UTF8 : CP_ACP;
    if (len <= 0) len = MultiByteToWideChar(CP_ACP, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (len <= 0) return L"";
    std::wstring out(len, L'\0');
    MultiByteToWideChar(cp, 0, s.c_str(), (int)s.size(), &out[0], len);
    return out;
}

static std::wstring parent_dir(const std::wstring& p) {
    size_t pos = p.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"" : p.substr(0, pos + 1);
}

static std::wstring base_name(const std::wstring& p) {
    size_t pos = p.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? p : p.substr(pos + 1);
}

static std::wstring stem_name(const std::wstring& p) {
    std::wstring name = base_name(p);
    size_t dot = name.find_last_of(L'.');
    if (dot == std::wstring::npos || dot == 0) return name;
    return name.substr(0, dot);
}

static bool is_abs_path(const std::wstring& p) {
    if (p.size() >= 2 && p[1] == L':') return true;
    if (p.size() >= 2 && ((p[0] == L'\\' && p[1] == L'\\') || (p[0] == L'/' && p[1] == L'/'))) return true;
    return false;
}

static std::wstring normalize_slashes(std::wstring p) {
    for (size_t i = 0; i < p.size(); ++i) {
        if (p[i] == L'/') p[i] = L'\\';
    }
    return p;
}

static std::wstring get_status_file_path() {
    DWORD len = GetTempPathW(0, nullptr);
    if (len == 0) return L"bmp.txt";
    std::wstring dir(len, L'\0');
    GetTempPathW(len, &dir[0]);
    while (!dir.empty() && dir.back() == L'\0') dir.pop_back();
    if (!dir.empty() && dir.back() != L'\\') dir.push_back(L'\\');
    return dir + L"bmp.txt";
}

static void write_status_file(const std::wstring& status_path, const std::wstring& value) {
    HANDLE hFile = CreateFileW(
        status_path.c_str(),
        GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return;

    std::string utf8;
    if (!value.empty()) {
        int bytes = WideCharToMultiByte(CP_UTF8, 0, value.c_str(), (int)value.size(), nullptr, 0, nullptr, nullptr);
        if (bytes > 0) {
            utf8.resize(bytes);
            WideCharToMultiByte(CP_UTF8, 0, value.c_str(), (int)value.size(), &utf8[0], bytes, nullptr, nullptr);
        }
    }

    DWORD written = 0;
    if (!utf8.empty()) {
        WriteFile(hFile, utf8.data(), (DWORD)utf8.size(), &written, nullptr);
    }
    CloseHandle(hFile);
}

static BOOL WINAPI console_ctrl_handler(DWORD ctrl_type) {
    switch (ctrl_type) {
    case CTRL_C_EVENT:
    case CTRL_BREAK_EVENT:
    case CTRL_CLOSE_EVENT:
    case CTRL_LOGOFF_EVENT:
    case CTRL_SHUTDOWN_EVENT:
        g_quit.store(true);
        mciSendStringW(L"close bmp_track", nullptr, 0, nullptr);
        if (!g_status_file.empty()) {
            write_status_file(g_status_file, L"nothing");
        }
        return TRUE;
    default:
        return FALSE;
    }
}

static std::vector<Track> parse_m3u(const std::wstring& m3u_path) {
    HANDLE hFile = CreateFileW(
        m3u_path.c_str(), GENERIC_READ, FILE_SHARE_READ,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    std::vector<Track> tracks;
    if (hFile == INVALID_HANDLE_VALUE) return tracks;

    DWORD size = GetFileSize(hFile, nullptr);
    std::string data;
    if (size != INVALID_FILE_SIZE && size > 0) {
        data.resize(size);
        DWORD read = 0;
        ReadFile(hFile, &data[0], size, &read, nullptr);
        data.resize(read);
    }
    CloseHandle(hFile);

    if (data.size() >= 3 &&
        (unsigned char)data[0] == 0xEF &&
        (unsigned char)data[1] == 0xBB &&
        (unsigned char)data[2] == 0xBF) {
        data.erase(0, 3);
    }

    std::wstring dir = parent_dir(normalize_slashes(m3u_path));
    std::wstring pending_title;

    size_t start = 0;
    while (start <= data.size()) {
        size_t end = data.find('\n', start);
        std::string line = (end == std::string::npos) ? data.substr(start) : data.substr(start, end - start);
        std::wstring wline = trim_ws(decode_line(line));

        if (!wline.empty()) {
            if (wline.rfind(L"#EXTINF:", 0) == 0) {
                size_t comma = wline.find(L',');
                if (comma != std::wstring::npos) {
                    pending_title = trim_ws(wline.substr(comma + 1));
                }
            } else if (wline[0] != L'#') {
                std::wstring p = normalize_slashes(wline);
                if (!is_abs_path(p)) p = dir + p;
                std::wstring title = pending_title.empty() ? base_name(p) : pending_title;
                pending_title.clear();
                tracks.push_back({title, p});
            }
        }

        if (end == std::string::npos) break;
        start = end + 1;
    }
    return tracks;
}

static std::wstring mci_query_mode() {
    wchar_t buf[64] = {};
    if (mciSendStringW(L"status bmp_track mode", buf, 64, nullptr) != 0) return L"";
    return buf;
}

int main() {
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return 1;

    bool shuffle = false;
    bool loop = false;
    std::wstring m3u_arg;

    for (int i = 1; i < argc; ++i) {
        std::wstring arg = argv[i];
        if (arg == L"-shuffle" || arg == L"--shuffle") shuffle = true;
        else if (arg == L"-loop" || arg == L"--loop") loop = true;
        else if (arg == L"-h" || arg == L"--help") {
            std::wcout << L"Usage: bmp.exe [-shuffle] [-loop] <m3u-file>\n";
            LocalFree(argv);
            return 0;
        } else if (m3u_arg.empty()) {
            m3u_arg = arg;
        }
    }
    LocalFree(argv);

    g_status_file = get_status_file_path();
    SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
    write_status_file(g_status_file, L"nothing");

    if (m3u_arg.empty()) {
        std::wcerr << L"Usage: bmp.exe [-shuffle] [-loop] <m3u-file>\n";
        return 1;
    }

    std::vector<Track> tracks = parse_m3u(m3u_arg);
    if (tracks.empty()) {
        std::wcerr << L"No playable tracks found in: " << m3u_arg << L"\n";
        return 1;
    }

    std::vector<size_t> order(tracks.size());
    for (size_t i = 0; i < tracks.size(); ++i) order[i] = i;

    std::mt19937 rng((unsigned)std::chrono::steady_clock::now().time_since_epoch().count());
    auto reshuffle = [&]() { std::shuffle(order.begin(), order.end(), rng); };
    if (shuffle) reshuffle();

    std::wcout << L"Loaded " << tracks.size() << L" track(s)"
               << (shuffle ? L" [shuffle]" : L"")
               << (loop ? L" [loop]" : L"")
               << L". Keys: [n]ext [p]rev [space]pause [q]uit\n";

    size_t pos = 0;
    while (!g_quit.load()) {
        const Track& t = tracks[order[pos]];
        const std::wstring song_stem = stem_name(t.path);
        std::wcout << L"(" << (pos + 1) << L"/" << order.size() << L") " << t.title << L"\n";

        mciSendStringW(L"close bmp_track", nullptr, 0, nullptr);
        std::wstring open_cmd = L"open \"" + t.path + L"\" alias bmp_track";
        if (mciSendStringW(open_cmd.c_str(), nullptr, 0, nullptr) != 0) {
            std::wcerr << L"  Skip (cannot open): " << t.path << L"\n";
            write_status_file(g_status_file, L"nothing");
            if (pos + 1 < order.size()) {
                ++pos;
            } else if (loop) {
                pos = 0;
                if (shuffle) reshuffle();
            } else {
                break;
            }
            continue;
        }

        if (mciSendStringW(L"play bmp_track", nullptr, 0, nullptr) != 0) {
            std::wcerr << L"  Skip (play failed): " << t.path << L"\n";
            mciSendStringW(L"close bmp_track", nullptr, 0, nullptr);
            write_status_file(g_status_file, L"nothing");
            if (pos + 1 < order.size()) {
                ++pos;
            } else if (loop) {
                pos = 0;
                if (shuffle) reshuffle();
            } else {
                break;
            }
            continue;
        }

        write_status_file(g_status_file, song_stem);

        bool paused = false;
        int nav = 0;

        while (!g_quit.load()) {
            std::wstring mode = mci_query_mode();
            if (mode.empty() || mode == L"stopped") break;

            if (_kbhit()) {
                int ch = _getch();
                if (ch == 'q' || ch == 'Q') {
                    g_quit.store(true);
                    write_status_file(g_status_file, L"nothing");
                    break;
                } else if (ch == 'n' || ch == 'N') {
                    nav = 1;
                    write_status_file(g_status_file, L"nothing");
                    break;
                } else if (ch == 'p' || ch == 'P') {
                    nav = -1;
                    write_status_file(g_status_file, L"nothing");
                    break;
                } else if (ch == ' ') {
                    if (!paused) {
                        mciSendStringW(L"pause bmp_track", nullptr, 0, nullptr);
                        paused = true;
                        write_status_file(g_status_file, L"nothing");
                        std::wcout << L"  [paused]\n";
                    } else {
                        mciSendStringW(L"resume bmp_track", nullptr, 0, nullptr);
                        paused = false;
                        write_status_file(g_status_file, song_stem);
                        std::wcout << L"  [resumed]\n";
                    }
                }
            }
            Sleep(50);
        }

        mciSendStringW(L"close bmp_track", nullptr, 0, nullptr);
        write_status_file(g_status_file, L"nothing");

        if (g_quit.load()) break;

        if (nav == -1) {
            pos = (pos == 0) ? (order.size() - 1) : (pos - 1);
        } else if (nav == 1) {
            pos = (pos + 1 >= order.size()) ? 0 : (pos + 1);
        } else {
            if (pos + 1 < order.size()) {
                ++pos;
            } else if (loop) {
                pos = 0;
                if (shuffle) reshuffle();
            } else {
                break;
            }
        }
    }

    write_status_file(g_status_file, L"nothing");
    return 0;
}
