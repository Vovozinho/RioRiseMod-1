#include <jni.h>
#include <android/log.h>
#include <dirent.h>
#include <fcntl.h>
#include <sys/uio.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <unordered_map>
#include <fstream>
#include <sstream>
#include <thread>
#include <atomic>
#include <mutex>
#include <cstdint>
#include <algorithm>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "RioRiseMod", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "RioRiseMod", __VA_ARGS__)

struct Config {
    std::string gamePackage = "com.rio.rise";
    std::string targetLib = "libil2cpp.so";
    std::unordered_map<std::string, uint64_t> offsets;
    std::unordered_map<std::string, std::string> patterns;
    uint64_t maxMoney = 999999999ULL;
    int moneyIntervalMs = 1200;
    float espDist = 220.f;
    float aimFov = 120.f;
    float aimSmooth = 8.f;
};

static Config g_cfg;
static std::atomic<bool> g_running{false};
static std::atomic<bool> g_money{true};
static std::atomic<bool> g_aimbot{true};
static std::atomic<bool> g_esp{true};
static std::atomic<bool> g_speed{false};
static std::atomic<int> g_tick{0};
static std::mutex g_mtx;
static std::string g_status = "idle";
static std::string g_cfgPath;
static pid_t g_pid = -1;
static uint64_t g_base = 0;
static std::thread g_worker;

static std::string jstr(JNIEnv* env, jstring js) {
    if (!js) return "";
    const char* c = env->GetStringUTFChars(js, nullptr);
    std::string s = c ? c : "";
    env->ReleaseStringUTFChars(js, c);
    return s;
}

static uint64_t parseHex(const std::string& s) {
    if (s.empty()) return 0;
    return std::stoull(s, nullptr, 16);
}

static int jsonGetInt(const std::string& s, const char* key, int def) {
    std::string k = std::string("\"") + key + "\"";
    auto p = s.find(k);
    if (p == std::string::npos) return def;
    p = s.find(':', p);
    if (p == std::string::npos) return def;
    ++p;
    while (p < s.size() && (s[p]==' '||s[p]=='\t'||s[p]=='\n'||s[p]=='\r')) ++p;
    bool neg = false;
    if (p < s.size() && s[p]=='-') { neg = true; ++p; }
    if (p >= s.size() || !isdigit((unsigned char)s[p])) return def;
    long v = 0;
    while (p < s.size() && isdigit((unsigned char)s[p])) { v = v*10 + (s[p]-'0'); ++p; }
    return neg ? -(int)v : (int)v;
}

static float jsonGetFloat(const std::string& s, const char* key, float def) {
    std::string k = std::string("\"") + key + "\"";
    auto p = s.find(k);
    if (p == std::string::npos) return def;
    p = s.find(':', p);
    if (p == std::string::npos) return def;
    ++p;
    while (p < s.size() && (s[p]==' '||s[p]=='\t'||s[p]=='\n'||s[p]=='\r')) ++p;
    size_t e = p;
    while (e < s.size() && (isdigit((unsigned char)s[e])||s[e]=='.'||s[e]=='-')) ++e;
    if (e == p) return def;
    try { return std::stof(s.substr(p, e-p)); } catch (...) { return def; }
}

static std::string jsonGetStr(const std::string& s, const char* key, const std::string& def) {
    std::string k = std::string("\"") + key + "\"";
    auto p = s.find(k);
    if (p == std::string::npos) return def;
    p = s.find(':', p);
    if (p == std::string::npos) return def;
    p = s.find('"', p+1);
    if (p == std::string::npos) return def;
    auto e = s.find('"', p+1);
    if (e == std::string::npos) return def;
    return s.substr(p+1, e-p-1);
}

static void parseOffsets(const std::string& s) {
    auto p = s.find("\"offsets\"");
    if (p == std::string::npos) return;
    p = s.find('{', p);
    auto e = s.find('}', p);
    if (p == std::string::npos || e == std::string::npos) return;
    std::string body = s.substr(p+1, e-p-1);
    std::stringstream ss(body);
    std::string line;
    while (std::getline(ss, line, ',')) {
        auto k1 = line.find('"');
        auto k2 = line.find('"', k1+1);
        auto c = line.find(':', k2+1);
        auto v1 = line.find('"', c+1);
        auto v2 = line.find('"', v1+1);
        if (k1==std::string::npos||k2==std::string::npos||v1==std::string::npos||v2==std::string::npos) continue;
        std::string key = line.substr(k1+1, k2-k1-1);
        std::string val = line.substr(v1+1, v2-v1-1);
        g_cfg.offsets[key] = parseHex(val);
    }
}

static void parsePatterns(const std::string& s) {
    auto p = s.find("\"patterns\"");
    if (p == std::string::npos) return;
    p = s.find('{', p);
    auto e = s.find('}', p);
    if (p == std::string::npos || e == std::string::npos) return;
    std::string body = s.substr(p+1, e-p-1);
    std::stringstream ss(body);
    std::string line;
    while (std::getline(ss, line, ',')) {
        auto k1 = line.find('"');
        auto k2 = line.find('"', k1+1);
        auto c = line.find(':', k2+1);
        auto v1 = line.find('"', c+1);
        auto v2 = line.find('"', v1+1);
        if (k1==std::string::npos||k2==std::string::npos||v1==std::string::npos||v2==std::string::npos) continue;
        std::string key = line.substr(k1+1, k2-k1-1);
        std::string val = line.substr(v1+1, v2-v1-1);
        g_cfg.patterns[key] = val;
    }
}

static bool loadConfig(const std::string& path) {
    std::ifstream f(path);
    if (!f) return false;
    std::stringstream ss; ss << f.rdbuf();
    std::string s = ss.str();
    if (s.empty()) return false;
    std::lock_guard<std::mutex> lk(g_mtx);
    g_cfg.gamePackage = jsonGetStr(s, "game_package", g_cfg.gamePackage);
    g_cfg.targetLib = jsonGetStr(s, "target_lib", g_cfg.targetLib);
    g_cfg.maxMoney = (uint64_t)jsonGetInt(s, "max_money", (int)g_cfg.maxMoney);
    g_cfg.moneyIntervalMs = jsonGetInt(s, "money_write_interval_ms", g_cfg.moneyIntervalMs);
    g_cfg.espDist = jsonGetFloat(s, "esp_max_distance", g_cfg.espDist);
    g_cfg.aimFov = jsonGetFloat(s, "aim_fov", g_cfg.aimFov);
    g_cfg.aimSmooth = jsonGetFloat(s, "aim_smooth", g_cfg.aimSmooth);
    parseOffsets(s);
    parsePatterns(s);
    g_status = "config ok";
    return true;
}

static pid_t findPidByPkg(const std::string& pkg) {
    DIR* dir = opendir("/proc");
    if (!dir) return -1;
    struct dirent* de;
    while ((de = readdir(dir)) != nullptr) {
        if (de->d_name[0] < '0' || de->d_name[0] > '9') continue;
        char cmdPath[64]; snprintf(cmdPath, sizeof(cmdPath), "/proc/%s/cmdline", de->d_name);
        FILE* f = fopen(cmdPath, "r");
        if (!f) continue;
        char buf[256] = {0};
        fread(buf, 1, sizeof(buf)-1, f);
        fclose(f);
        if (pkg == std::string(buf)) {
            pid_t pid = (pid_t)atoi(de->d_name);
            closedir(dir);
            return pid;
        }
    }
    closedir(dir);
    return -1;
}

static uint64_t findModuleBase(pid_t pid, const std::string& lib) {
    char mapsPath[64]; snprintf(mapsPath, sizeof(mapsPath), "/proc/%d/maps", pid);
    FILE* f = fopen(mapsPath, "r");
    if (!f) return 0;
    char line[512];
    uint64_t base = 0;
    while (fgets(line, sizeof(line), f)) {
        if (strstr(line, lib.c_str())) {
            unsigned long start = 0;
            sscanf(line, "%lx-%*lx", &start);
            base = (uint64_t)start;
            break;
        }
    }
    fclose(f);
    return base;
}

static bool readMem(pid_t pid, uint64_t addr, void* out, size_t len) {
    struct iovec local{out, len};
    struct iovec remote{(void*)addr, len};
    ssize_t n = process_vm_readv(pid, &local, 1, &remote, 1, 0);
    return n == (ssize_t)len;
}

static bool writeMem(pid_t pid, uint64_t addr, const void* data, size_t len) {
    struct iovec local{(void*)data, len};
    struct iovec remote{(void*)addr, len};
    ssize_t n = process_vm_writev(pid, &local, 1, &remote, 1, 0);
    return n == (ssize_t)len;
}

static bool writeU64(uint64_t addr, uint64_t val) {
    return writeMem(g_pid, addr, &val, sizeof(val));
}
static bool writeF32(uint64_t addr, float val) {
    return writeMem(g_pid, addr, &val, sizeof(val));
}

static void workerLoop() {
    while (g_running.load()) {
        g_tick.fetch_add(1);
        pid_t pid = findPidByPkg(g_cfg.gamePackage);
        if (pid <= 0) {
            g_pid = -1; g_base = 0;
            g_status = "aguardando jogo: " + g_cfg.gamePackage;
            std::this_thread::sleep_for(std::chrono::milliseconds(1500));
            continue;
        }
        g_pid = pid;
        uint64_t base = findModuleBase(pid, g_cfg.targetLib);
        if (base == 0) {
            g_base = 0;
            g_status = "jogo achado, lib nao encontrada: " + g_cfg.targetLib;
            std::this_thread::sleep_for(std::chrono::milliseconds(1500));
            continue;
        }
        g_base = base;
        {
            char buf[128];
            snprintf(buf, sizeof(buf), "ativo pid=%d base=0x%llx", pid, (unsigned long long)base);
            g_status = buf;
        }

        // money
        if (g_money.load()) {
            auto it1 = g_cfg.offsets.find("local_money");
            auto it2 = g_cfg.offsets.find("wallet_money");
            if (it1 != g_cfg.offsets.end() && it1->second) writeU64(base + it1->second, g_cfg.maxMoney);
            if (it2 != g_cfg.offsets.end() && it2->second) writeU64(base + it2->second, g_cfg.maxMoney);
        }
        // speed
        if (g_speed.load()) {
            auto it = g_cfg.offsets.find("player_speed");
            if (it != g_cfg.offsets.end() && it->second) writeF32(base + it->second, 12.0f);
        }
        // aimbot/esp flags are exposed to UI; full entity/w2s needs per-build offsets
        std::this_thread::sleep_for(std::chrono::milliseconds(std::max(200, g_cfg.moneyIntervalMs)));
    }
    g_status = "parado";
}

extern "C" {

JNIEXPORT jboolean JNICALL
Java_com_zeronex_riorise_NativeBridge_initEngine(JNIEnv* env, jclass, jstring pkgJ, jstring libJ, jstring cfgJ) {
    std::string pkg = jstr(env, pkgJ);
    std::string lib = jstr(env, libJ);
    g_cfgPath = jstr(env, cfgJ);
    if (!pkg.empty()) g_cfg.gamePackage = pkg;
    if (!lib.empty()) g_cfg.targetLib = lib;
    loadConfig(g_cfgPath);
    if (g_running.load()) return JNI_TRUE;
    g_running.store(true);
    g_worker = std::thread(workerLoop);
    g_worker.detach();
    g_status = "engine iniciada";
    LOGI("initEngine pkg=%s lib=%s cfg=%s", g_cfg.gamePackage.c_str(), g_cfg.targetLib.c_str(), g_cfgPath.c_str());
    return JNI_TRUE;
}

JNIEXPORT void JNICALL
Java_com_zeronex_riorise_NativeBridge_setFeature(JNIEnv* env, jclass, jstring keyJ, jboolean enabled) {
    std::string key = jstr(env, keyJ);
    bool v = enabled == JNI_TRUE;
    if (key == "money") g_money.store(v);
    else if (key == "aimbot") g_aimbot.store(v);
    else if (key == "esp") g_esp.store(v);
    else if (key == "speed") g_speed.store(v);
    LOGI("feature %s=%d", key.c_str(), v);
}

JNIEXPORT void JNICALL
Java_com_zeronex_riorise_NativeBridge_setInt(JNIEnv* env, jclass, jstring keyJ, jint value) {
    std::string key = jstr(env, keyJ);
    std::lock_guard<std::mutex> lk(g_mtx);
    if (key == "max_money") g_cfg.maxMoney = (uint64_t)value;
    if (key == "money_write_interval_ms") g_cfg.moneyIntervalMs = value;
}

JNIEXPORT void JNICALL
Java_com_zeronex_riorise_NativeBridge_setFloat(JNIEnv* env, jclass, jstring keyJ, jfloat value) {
    std::string key = jstr(env, keyJ);
    std::lock_guard<std::mutex> lk(g_mtx);
    if (key == "aim_fov") g_cfg.aimFov = value;
    if (key == "aim_smooth") g_cfg.aimSmooth = value;
    if (key == "esp_max_distance") g_cfg.espDist = value;
}

JNIEXPORT jstring JNICALL
Java_com_zeronex_riorise_NativeBridge_getStatus(JNIEnv* env, jclass) {
    std::lock_guard<std::mutex> lk(g_mtx);
    std::string s = g_status;
    s += " | money=" + std::string(g_money.load()?"on":"off");
    s += " aimbot=" + std::string(g_aimbot.load()?"on":"off");
    s += " esp=" + std::string(g_esp.load()?"on":"off");
    s += " speed=" + std::string(g_speed.load()?"on":"off");
    return env->NewStringUTF(s.c_str());
}

JNIEXPORT void JNICALL
Java_com_zeronex_riorise_NativeBridge_reloadConfig(JNIEnv* env, jclass, jstring pathJ) {
    std::string p = jstr(env, pathJ);
    if (p.empty()) p = g_cfgPath;
    loadConfig(p);
}

JNIEXPORT void JNICALL
Java_com_zeronex_riorise_NativeBridge_tick(JNIEnv*, jclass) {
    g_tick.fetch_add(1);
}

JNIEXPORT void JNICALL
Java_com_zeronex_riorise_NativeBridge_shutdown(JNIEnv*, jclass) {
    g_running.store(false);
    g_status = "parado";
}

} // extern "C"
