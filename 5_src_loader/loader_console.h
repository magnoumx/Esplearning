#pragma once
#ifndef LOADER_CONSOLE_H
#define LOADER_CONSOLE_H

#include <windows.h>
#include <psapi.h>
#include <cstdio>
#include <cstdarg>
#include <string>
#include <vector>
#include <ctime>
#pragma comment(lib, "psapi.lib")

/* ---- ANSI color codes ---- */
#define ANSI_RESET   "\x1b[0m"
#define ANSI_BOLD    "\x1b[1m"
#define ANSI_DIM     "\x1b[2m"
#define ANSI_UNDERLINE "\x1b[4m"

/* Colors: RGB format for 24-bit color */
#define ANSI_COLOR_BLURPLE   "\x1b[38;2;88;101;242m"    /* Discord Blurple: #5865F2 */
#define ANSI_COLOR_GREEN     "\x1b[38;2;87;242;135m"    /* Discord Green: #57F287 */
#define ANSI_COLOR_RED       "\x1b[38;2;237;66;69m"     /* Discord Red: #ED4245 */
#define ANSI_COLOR_YELLOW    "\x1b[38;2;255;178;36m"    /* Nexus Yellow */
#define ANSI_COLOR_CYAN      "\x1b[38;2;88;204;220m"    /* Cyan for highlights */
#define ANSI_COLOR_GRAY      "\x1b[38;2;127;144;132m"   /* Dim gray */
#define ANSI_COLOR_WHITE     "\x1b[38;2;238;245;239m"   /* Off-white text */

class ConsoleSession {
private:
    DWORD sessionStartTime;
    DWORD processId;
    PROCESS_MEMORY_COUNTERS memStats;
    int consoleWidth;
    int consolePadding;

public:
    ConsoleSession() 
        : sessionStartTime(GetTickCount()), 
          processId(GetCurrentProcessId()),
          consoleWidth(80),
          consolePadding(2) {
        memset(&memStats, 0, sizeof(memStats));
        initConsole();
    }

    void initConsole() {
        HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
        SetConsoleOutputCP(CP_UTF8);
        SetConsoleCP(CP_UTF8);
        SetConsoleTitleA("The Nexus - Loader");

        DWORD mode = 0;
        if (GetConsoleMode(hOut, &mode)) {
            SetConsoleMode(hOut, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
        }

        CONSOLE_SCREEN_BUFFER_INFO info;
        if (GetConsoleScreenBufferInfo(hOut, &info)) {
            int cols = info.srWindow.Right - info.srWindow.Left + 1;
            int rows = info.srWindow.Bottom - info.srWindow.Top + 1;
            
            if (cols < 100 || rows < 35) {
                COORD buf = {(SHORT)(cols < 100 ? 100 : cols), (SHORT)(rows < 35 ? 35 : rows)};
                SetConsoleScreenBufferSize(hOut, buf);
                SMALL_RECT win = {0, 0, (SHORT)(buf.X - 1), (SHORT)(buf.Y - 1)};
                SetConsoleWindowInfo(hOut, TRUE, &win);
            }

            consoleWidth = cols;
            consolePadding = (cols > 80) ? (cols - 80) / 2 : 2;
        }
    }

    std::string getPadding() const {
        return std::string(consolePadding, ' ');
    }

    std::string getCurrentTime() const {
        SYSTEMTIME st;
        GetLocalTime(&st);
        char buf[16];
        snprintf(buf, sizeof(buf), "%02u:%02u:%02u", 
                 (unsigned)st.wHour, (unsigned)st.wMinute, (unsigned)st.wSecond);
        return std::string(buf);
    }

    std::string getUptime() const {
        DWORD elapsed = GetTickCount() - sessionStartTime;
        unsigned ms = elapsed % 1000;
        unsigned sec = (elapsed / 1000) % 60;
        unsigned min = (elapsed / 60000) % 60;
        unsigned hr = elapsed / 3600000;

        char buf[32];
        if (hr > 0)
            snprintf(buf, sizeof(buf), "%u:%02u:%02u.%03u", hr, min, sec, ms);
        else if (min > 0)
            snprintf(buf, sizeof(buf), "%u:%02u.%03u", min, sec, ms);
        else
            snprintf(buf, sizeof(buf), "%u.%03u", sec, ms);
        return std::string(buf);
    }

    bool getMemoryStats(unsigned long& workingMB, unsigned long& privateMB) {
        HANDLE proc = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, processId);
        if (!proc) return false;

        PROCESS_MEMORY_COUNTERS pmc;
        if (GetProcessMemoryInfo(proc, &pmc, sizeof(pmc))) {
            workingMB = pmc.WorkingSetSize / (1024 * 1024);
            privateMB = pmc.PrivateUsage / (1024 * 1024);
            CloseHandle(proc);
            return true;
        }
        CloseHandle(proc);
        return false;
    }

    DWORD getProcessId() const { return processId; }

    void printRawLine(const char* fmt, ...) {
        va_list ap;
        va_start(ap, fmt);
        vprintf(fmt, ap);
        va_end(ap);
        fflush(stdout);
    }

    void printPaddedLine(const std::string& line) {
        printf("%s%s%s\n", getPadding().c_str(), line.c_str(), ANSI_RESET);
        fflush(stdout);
    }

    void printBanner() {
        printf("\n");
        
        /* THE NEXUS ASCII art in gradient green */
        static const char* art[5] = {
            "### # # ###   #  # ### # # # # ###",
            " #  # # #     ## # #   # # # # #  ",
            " #  ### ##    # ## ##   #  # # ###",
            " #  # # #     #  # #   # # # #   #",
            " #  # # ###   #  # ### # # ### ###",
        };
        
        static const int shades[5][3] = {
            {166, 245, 173},
            {92, 232, 106},
            {31, 204, 44},
            {0, 181, 1},
            {0, 143, 1}
        };

        for (int r = 0; r < 5; ++r) {
            char fg[32];
            snprintf(fg, sizeof(fg), "\x1b[38;2;%d;%d;%dm", shades[r][0], shades[r][1], shades[r][2]);
            std::string line = std::string(fg) + getPadding();
            for (const char* c = art[r]; *c; ++c) {
                line += (*c == '#') ? "██" : "  ";
            }
            printPaddedLine(line);
        }

        printf("\n");
        
        char subline[128];
        snprintf(subline, sizeof(subline), "%s%sNEXUS LOADER%s  ·  Build %s", 
                 getPadding().c_str(), ANSI_COLOR_GRAY, ANSI_RESET, __DATE__);
        printPaddedLine(subline);

        /* Separator line */
        std::string sep = getPadding() + ANSI_COLOR_GRAY;
        for (int i = 0; i < 68; ++i) sep += "─";
        printPaddedLine(sep + ANSI_RESET);
        printf("\n");
    }

    void printStep(const std::string& label) {
        printf("%s%s[%s%s...%s]%s  %s%s%s\n",
               getPadding().c_str(),
               ANSI_COLOR_GRAY, getCurrentTime().c_str(), 
               ANSI_RESET, ANSI_COLOR_GRAY,
               ANSI_RESET,
               ANSI_COLOR_BLURPLE, label.c_str(), ANSI_RESET);
        fflush(stdout);
    }

    void printOk(const std::string& label) {
        printf("%s%s[%s%s✓%s]%s  %s%s%s\n",
               getPadding().c_str(),
               ANSI_COLOR_GRAY, getCurrentTime().c_str(),
               ANSI_RESET, ANSI_COLOR_GRAY,
               ANSI_RESET,
               ANSI_COLOR_GREEN, label.c_str(), ANSI_RESET);
        fflush(stdout);
    }

    void printWarn(const std::string& label) {
        printf("%s%s[%s%s⚠%s]%s  %s%s%s\n",
               getPadding().c_str(),
               ANSI_COLOR_GRAY, getCurrentTime().c_str(),
               ANSI_RESET, ANSI_COLOR_GRAY,
               ANSI_RESET,
               ANSI_COLOR_YELLOW, label.c_str(), ANSI_RESET);
        fflush(stdout);
    }

    void printFail(const std::string& label) {
        printf("%s%s[%s%s✗%s]%s  %s%s%s\n",
               getPadding().c_str(),
               ANSI_COLOR_GRAY, getCurrentTime().c_str(),
               ANSI_RESET, ANSI_COLOR_GRAY,
               ANSI_RESET,
               ANSI_COLOR_RED, label.c_str(), ANSI_RESET);
        fflush(stdout);
    }

    void printProgress(int current, int total, const std::string& label) {
        int barWidth = 40;
        int filled = (current * barWidth) / total;
        
        std::string bar = "[";
        for (int i = 0; i < barWidth; ++i) {
            if (i < filled)
                bar += ANSI_COLOR_GREEN + "█" + ANSI_RESET;
            else
                bar += ANSI_COLOR_GRAY + "░" + ANSI_RESET;
        }
        bar += "]";

        int percent = (current * 100) / total;
        printf("\r%s%s %s  %s%d%%%s",
               getPadding().c_str(), bar.c_str(), label.c_str(),
               ANSI_COLOR_CYAN, percent, ANSI_RESET);
        fflush(stdout);

        if (current >= total)
            printf("\n");
    }

    void printSessionInfo() {
        printf("\n");
        printPaddedLine(std::string(ANSI_COLOR_GRAY) + "─ Session Info ─" + ANSI_RESET);

        char info[256];
        snprintf(info, sizeof(info), "%sProcess ID%s: %u", 
                 ANSI_COLOR_BLURPLE, ANSI_RESET, processId);
        printPaddedLine(info);

        snprintf(info, sizeof(info), "%sUptime%s: %s", 
                 ANSI_COLOR_BLURPLE, ANSI_RESET, getUptime().c_str());
        printPaddedLine(info);

        unsigned long workMB = 0, privMB = 0;
        if (getMemoryStats(workMB, privMB)) {
            snprintf(info, sizeof(info), "%sMemory%s: %lu MB working, %lu MB private", 
                     ANSI_COLOR_BLURPLE, ANSI_RESET, workMB, privMB);
            printPaddedLine(info);
        }

        printf("\n");
    }

    void printError(const std::string& title, const std::string& detail) {
        printf("\n");
        printPaddedLine(std::string(ANSI_COLOR_RED) + ANSI_BOLD + "ERROR: " + title + ANSI_RESET);
        
        if (!detail.empty()) {
            printPaddedLine(std::string(ANSI_COLOR_GRAY) + detail + ANSI_RESET);
        }
        printf("\n");
    }

    void printSuccess(const std::string& title, const std::string& detail = "") {
        printf("\n");
        printPaddedLine(std::string(ANSI_COLOR_GREEN) + ANSI_BOLD + "SUCCESS: " + title + ANSI_RESET);
        
        if (!detail.empty()) {
            printPaddedLine(std::string(ANSI_COLOR_GRAY) + detail + ANSI_RESET);
        }
        printf("\n");
    }
};

#endif /* LOADER_CONSOLE_H */
