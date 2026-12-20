/* LuckyWild.exe - small launcher (contains no game data).
 *
 *   LuckyWild.exe                       build the game the first time, then start it
 *   LuckyWild.exe --prepare --game=<luckywld.zip> --mcu=<namcoc68.zip> --data=<folder>
 *                                       build into <folder>\game (RecompLauncher "prepare")
 *   LuckyWild.exe --data=<folder>       start the game kept in <folder>\game (RecompLauncher "start")
 *
 * Exit codes: 0 fine, 1 build failed, 3 game not set up yet.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>

static char dir[MAX_PATH];          /* folder of this exe (the project folder) */

static int file_exists(const char *p) { DWORD a = GetFileAttributesA(p); return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY); }

static int run(const char *cmdline, const char *cwd, int wait, int show_console)
{
    STARTUPINFOA si; PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si); si.cb = sizeof si;
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE), err = GetStdHandle(STD_ERROR_HANDLE);
    if (out && out != INVALID_HANDLE_VALUE) {
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE); si.hStdOutput = out; si.hStdError = err ? err : out;
    }
    char buf[4096]; snprintf(buf, sizeof buf, "%s", cmdline);
    if (!CreateProcessA(NULL, buf, NULL, NULL, TRUE, show_console ? 0 : CREATE_NO_WINDOW, NULL, cwd, &si, &pi)) return -1;
    DWORD code = 0;
    if (wait) { WaitForSingleObject(pi.hProcess, INFINITE); GetExitCodeProcess(pi.hProcess, &code); }
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    return (int)code;
}

static const char *find_python(void)
{
    if (run("py -3 --version", dir, 1, 0) == 0) return "py -3";
    if (run("python --version", dir, 1, 0) == 0) return "python";
    return NULL;
}

static const char *arg_value(int argc, char **argv, const char *name)
{
    size_t n = strlen(name);
    for (int i = 1; i < argc; i++) if (!strncmp(argv[i], name, n) && argv[i][n] == '=') return argv[i] + n + 1;
    return NULL;
}

static int has_flag(int argc, char **argv, const char *f) { for (int i = 1; i < argc; i++) if (!strcmp(argv[i], f)) return 1; return 0; }

int main(int argc, char **argv)
{
    GetModuleFileNameA(NULL, dir, sizeof dir);
    char *s = strrchr(dir, '\\'); if (s) *s = 0;
    SetCurrentDirectoryA(dir);

    const char *data = arg_value(argc, argv, "--data");
    char gamedir[MAX_PATH], exe[MAX_PATH + 64], ok[MAX_PATH + 16], cmd[4096];
    if (data) snprintf(gamedir, sizeof gamedir, "%s\\game", data);
    else snprintf(gamedir, sizeof gamedir, "%s", dir);
    snprintf(exe, sizeof exe, "%s\\Play Lucky and Wild.exe", gamedir);
    snprintf(ok, sizeof ok, "%s\\build.ok", gamedir);

    if (has_flag(argc, argv, "--prepare")) {
        const char *game = arg_value(argc, argv, "--game"), *mcu = arg_value(argc, argv, "--mcu");
        const char *py = find_python();
        if (!py) { printf("Python 3 was not found. Install it from https://www.python.org/downloads/ (tick \"Add python.exe to PATH\").\n"); return 1; }
        CreateDirectoryA(data ? data : dir, NULL);
        CreateDirectoryA(gamedir, NULL);
        snprintf(cmd, sizeof cmd, "%s \"%s\\tools\\build.py\" --no-run --data=\"%s\"%s%s%s%s%s%s", py, dir, gamedir,
                 game ? " --game=\"" : "", game ? game : "", game ? "\"" : "",
                 mcu ? " --mcu=\"" : "", mcu ? mcu : "", mcu ? "\"" : "");
        fflush(stdout);
        int r = run(cmd, dir, 1, 0);
        return r == 0 ? 0 : 1;
    }

    if (data) {
        if (!file_exists(exe) || !file_exists(ok)) return 3;
        snprintf(cmd, sizeof cmd, "\"%s\" --data=\"%s\"", exe, gamedir);
        run(cmd, gamedir, 0, 0);
        return 0;
    }

    /* double-clicked: build first if needed (visible window), then play */
    if (!file_exists(exe) || !file_exists(ok)) {
        snprintf(cmd, sizeof cmd, "cmd /c \"\"%s\\Build Lucky and Wild.bat\"\"", dir);
        return run(cmd, dir, 1, 1);
    }
    snprintf(cmd, sizeof cmd, "\"%s\"", exe);
    run(cmd, dir, 0, 0);
    return 0;
}
