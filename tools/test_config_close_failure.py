"""Test close failures and overlapping saves through the real config writer.

The native test runs only in its temporary directory and never opens an
application configuration. An optional source path permits baseline comparison.
"""
import pathlib
import subprocess
import sys
import tempfile

repository = pathlib.Path(__file__).resolve().parent.parent
source = pathlib.Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else repository / '2_src_port/rr_config_crypt.c'
harness = r'''
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
static int fail_close;
static int plant_collision;
static char collision_path[1088];
static DWORD first_writer_id;
static HANDLE writer_paused, release_writer;
static int injected_close(FILE* file) {
    if (first_writer_id && GetCurrentThreadId() == first_writer_id) {
        SetEvent(writer_paused);
        WaitForSingleObject(release_writer, 10000);
    }
    int result = fclose(file);
    if (fail_close) { fail_close = 0; errno = ENOSPC; return EOF; }
    return result;
}
static errno_t injected_open(FILE** file, const char* path, const char* mode) {
    if (plant_collision && mode[0] == 'w') {
        plant_collision = 0;
        strcpy_s(collision_path, sizeof(collision_path), path);
        FILE* existing = NULL;
        if (fopen_s(&existing, path, "wb")) return EACCES;
        fputs("existing-file-marker", existing);
        fclose(existing);
    }
    return fopen_s(file, path, mode);
}
#define fclose injected_close
#define fopen_s injected_open
#include "@@SOURCE@@"
#undef fclose
#undef fopen_s
static size_t read_bytes(const char* path, unsigned char* out, size_t capacity) {
    FILE* file = NULL;
    if (fopen_s(&file, path, "rb")) return 0;
    size_t size = fread(out, 1, capacity, file);
    fclose(file);
    return size;
}
static int file_count(void) {
    WIN32_FIND_DATAA entry;
    HANDLE find = FindFirstFileA("*", &entry);
    int count = 0;
    if (find == INVALID_HANDLE_VALUE) return 0;
    do { if (!(entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) ++count; }
    while (FindNextFileA(find, &entry));
    FindClose(find);
    return count;
}
static int long_filename(void) {
    char directory[512], name[245], path[1088], plain[512] = {0};
    GetCurrentDirectoryA(sizeof(directory), directory);
    memset(name, 'a', 240);
    memcpy(name + 240, ".cfg", 5);
    snprintf(path, sizeof(path), "\\\\?\\%s\\%s", directory, name);
    const char* expected = "{\"font_size\":14}";
    int valid = config_encrypt_to_file(expected, path) &&
        config_decrypt_from_file(path, plain, sizeof(plain) - 1) == (int)strlen(expected) &&
        memcmp(plain, expected, strlen(expected)) == 0;
    DeleteFileA(path);
    printf("%s long_filename_round_trip\n", valid ? "PASS" : "FAIL");
    return valid;
}
static int collision_preserved(void) {
    plant_collision = 1;
    int saved = config_encrypt_to_file("{\"font_size\":14}", "appearance.cfg");
    unsigned char marker[64] = {0};
    size_t size = read_bytes(collision_path, marker, sizeof(marker));
    const char* expected = "existing-file-marker";
    int valid = saved && size == strlen(expected) && memcmp(marker, expected, size) == 0;
    DeleteFileA(collision_path);
    printf("%s existing_temporary_collision_preserved\n", valid ? "PASS" : "FAIL");
    return valid;
}
static DWORD WINAPI other_thread_error(void* unused) {
    (void)unused;
    char too_large[65538];
    memset(too_large, 'a', sizeof(too_large) - 1);
    too_large[sizeof(too_large) - 1] = 0;
    return config_encrypt_to_file(too_large, "appearance.cfg") ? 1 : 0;
}
static int isolated_errors(void) {
    config_encrypt_to_file(NULL, "appearance.cfg");
    char expected[256];
    strcpy_s(expected, sizeof(expected), config_crypt_get_error());
    HANDLE other = CreateThread(NULL, 0, other_thread_error, NULL, 0, NULL);
    if (!other) return 0;
    DWORD code = 1;
    if (WaitForSingleObject(other, 10000) == WAIT_OBJECT_0) GetExitCodeThread(other, &code);
    int valid = code == 0 && strcmp(expected, config_crypt_get_error()) == 0;
    CloseHandle(other);
    printf("%s per_thread_error_diagnostics\n", valid ? "PASS" : "FAIL");
    return valid;
}
static DWORD WINAPI first_writer(void* result) {
    first_writer_id = GetCurrentThreadId();
    *(int*)result = config_encrypt_to_file("{\"font_size\":14}", "appearance.cfg");
    return 0;
}
static int concurrent_saves(int external_writer) {
    writer_paused = CreateEventW(NULL, TRUE, FALSE, NULL);
    release_writer = CreateEventW(NULL, TRUE, FALSE, NULL);
    int first_result = 0;
    HANDLE first = CreateThread(NULL, 0, first_writer, &first_result, 0, NULL);
    if (!writer_paused || !release_writer || !first ||
        WaitForSingleObject(writer_paused, 10000) != WAIT_OBJECT_0) return 0;
    int second_result = 0;
    if (external_writer) {
        char module[MAX_PATH], command[MAX_PATH + 32];
        GetModuleFileNameA(NULL, module, sizeof(module));
        snprintf(command, sizeof(command), "\"%s\" --writer", module);
        STARTUPINFOA startup = {0};
        PROCESS_INFORMATION process = {0};
        startup.cb = sizeof(startup);
        if (CreateProcessA(module, command, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &process)) {
            DWORD code = 1;
            if (WaitForSingleObject(process.hProcess, 10000) == WAIT_OBJECT_0)
                GetExitCodeProcess(process.hProcess, &code);
            second_result = code == 0;
            CloseHandle(process.hThread);
            CloseHandle(process.hProcess);
        }
    } else {
        second_result = config_encrypt_to_file("{\"font_size\":18}", "appearance.cfg");
    }
    SetEvent(release_writer);
    if (WaitForSingleObject(first, 10000) != WAIT_OBJECT_0) return 0;
    first_writer_id = 0;
    char plain[512] = {0};
    const char* expected = "{\"font_size\":14}";
    int valid = config_decrypt_from_file("appearance.cfg", plain, sizeof(plain) - 1) == (int)strlen(expected) &&
                memcmp(plain, expected, strlen(expected)) == 0;
    printf("%s overlapping_%s first=%d second=%d\n",
           first_result && second_result ? "PASS" : "FAIL",
           external_writer ? "processes" : "threads", first_result, second_result);
    printf("%s last_completed_save_round_trip\n", valid ? "PASS" : "FAIL");
    CloseHandle(first);
    CloseHandle(writer_paused);
    CloseHandle(release_writer);
    return first_result && second_result && valid;
}
int main(int argc, char** argv) {
    if (argc > 1 && strcmp(argv[1], "--writer") == 0)
        return config_encrypt_to_file("{\"font_size\":18}", "appearance.cfg") ? 0 : 1;
    if (argc > 1 && strcmp(argv[1], "--cross-process") == 0)
        return concurrent_saves(1) ? 0 : 1;
    const char* original = "{\"font_size\":14}";
    const char* changed = "{\"font_size\":18}";
    unsigned char before[512], after[512];
    char plain[512] = {0};
    if (!config_encrypt_to_file(original, "appearance.cfg")) {
        fprintf(stderr, "SETUP FAILED: %s\n", config_crypt_get_error()); return 2;
    }
    size_t original_size = read_bytes("appearance.cfg", before, sizeof(before));
    int original_files = file_count();
    fail_close = 1;
    int save_result = config_encrypt_to_file(changed, "appearance.cfg");
    size_t after_size = read_bytes("appearance.cfg", after, sizeof(after));
    int rejected = !save_result && !fail_close;
    int preserved = original_size && original_size == after_size &&
                    memcmp(before, after, original_size) == 0;
    int cleaned = file_count() == original_files;
    printf("%s rejected_close_failure\n", rejected ? "PASS" : "FAIL");
    printf("%s preserved_previous_file\n", preserved ? "PASS" : "FAIL");
    printf("%s removed_failed_temporary\n", cleaned ? "PASS" : "FAIL");
    int recovered = config_encrypt_to_file(changed, "appearance.cfg") &&
        config_decrypt_from_file("appearance.cfg", plain, sizeof(plain) - 1) == (int)strlen(changed) &&
        memcmp(plain, changed, strlen(changed)) == 0;
    printf("%s subsequent_save_round_trip\n", recovered ? "PASS" : "FAIL");
    int concurrent = concurrent_saves(0);
    int long_name = long_filename();
    int collision = collision_preserved();
    int errors = isolated_errors();
    return rejected && preserved && cleaned && recovered && concurrent && long_name && collision && errors ? 0 : 1;
}
'''.replace('@@SOURCE@@', source.as_posix())

with tempfile.TemporaryDirectory(prefix='nexus-config-test-') as directory:
    directory = pathlib.Path(directory)
    c_file = directory / 'close_test.c'
    exe = directory / 'close_test.exe'
    c_file.write_text(harness, encoding='utf-8')
    subprocess.run(['cl', '/nologo', '/W3', '/MT', '/std:c11', '/D_CRT_SECURE_NO_WARNINGS',
                    '/I', str(repository / '2_src_port'), str(c_file),
                    f'/Fo:{directory / "close_test.obj"}', f'/Fe:{exe}', 'advapi32.lib'], check=True)
    normal = subprocess.run([str(exe)], cwd=directory).returncode
    cross_process = subprocess.run([str(exe), '--cross-process'], cwd=directory).returncode
    raise SystemExit(normal or cross_process)
