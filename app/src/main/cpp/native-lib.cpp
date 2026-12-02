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
#include <cctype>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "RioRiseMod", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "RioRiseMod", __VA_ARGS__)

static std::atomic<bool> g_running{false};
static std::atomic<bool> g_money{false};
static std::atomic<bool> g_aimbot{false};
static std::atomic<bool> g_esp{false};
static std::atomic<bool> g_speed{false};
static std::atomic<int>  g_tick{0};
static std::mutex g_mtx;
static std::string g_status = "idle";
static std::string g_cfgPath;
static pid_t g_pid = -1;
static uint64_t g_base = 0;
static std::thread g_worker;

struct MemRegion { uint64_t start; uint64_t end; bool writable; };

struct Config {
    std::string gamePackage = "com.rio.rise";
    std::string targetLib = "libil2cpp.so";
    std::unordered_map<std::string, uint64_t> offsets;
    std::unordered_map<std::string, std::string> patterns;
    uint64_t maxMoney = 999999999ULL;
    int moneyIntervalMs = 200;
    bool moneyFreeze = true;
    bool moneyValueScan = true;
    int scanMaxRegions = 64;
    int scanMaxHits = 128;
    float espDist = 220.f;
    float aimFov = 120.f;
    float aimSmooth = 8.f;
};
static Config g_cfg;

struct MoneyHit { uint64_t addr; uint8_t size; uint64_t last; };
static std::vector<MoneyHit> g_moneyHits;
static std::mutex g_hitsMtx;
static uint64_t g_lastScanMs = 0;

static std::string jstr(JNIEnv* env, jstring js) {
    if (!js) return {};
    const char* c = env->GetStringUTFChars(js, nullptr);
    std::string s = c ? c : "";
    env->ReleaseStringUTFChars(js, c);
    return s;
}

static uint64_t nowMs() {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL;
}

static int jsonGetInt(const std::string& s, const char* k, int def) {
    std::string key = std::string("\"") + k + "\"";
    auto p = s.find(key); if (p == std::string::npos) return def;
    p = s.find(':', p); if (p == std::string::npos) return def;
    ++p; while (p < s.size() && (s[p]==' '||s[p]=='\t'||s[p]=='\n'||s[p]=='\r')) ++p;
    bool neg = false; if (p < s.size() && s[p]=='-') { neg=true; ++p; }
    if (p >= s.size() || !(isdigit((unsigned char)s[p]))) { if (s.compare(p,4,"true")==0) return 1; if (s.compare(p,5,"false")==0) return 0; return def; }
    long long v=0; while (p < s.size() && isdigit((unsigned char)s[p])) { v = v*10 + (s[p]-'0'); ++p; }
    return (int)(neg ? -v : v);
}
static float jsonGetFloat(const std::string& s, const char* k, float def) {
    std::string key = std::string("\"") + k + "\"";
    auto p = s.find(key); if (p == std::string::npos) return def;
    p = s.find(':', p); if (p == std::string::npos) return def;
    ++p; while (p < s.size() && (s[p]==' '||s[p]=='\t'||s[p]=='\n'||s[p]=='\r')) ++p;
    char* end=nullptr; float v = strtof(s.c_str()+p, &end);
    if (end == s.c_str()+p) return def;
    return v;
}
static std::string jsonGetStr(const std::string& s, const char* k, const std::string& def) {
    std::string key = std::string("\"") + k + "\"";
    auto p = s.find(key); if (p == std::string::npos) return def;
    p = s.find(':', p); p = s.find('"', p+1); if (p == std::string::npos) return def;
    auto e = s.find('"', p+1); if (e == std::string::npos) return def;
    return s.substr(p+1, e-p-1);
}

static void parseFlatMap(const std::string& s, const char* obj, std::unordered_map<std::string,std::string>& out) {
    auto p = s.find(std::string("\"") + obj + "\"");
    if (p == std::string::npos) return;
    p = s.find('{', p); auto e = s.find('}', p);
    if (p == std::string::npos || e == std::string::npos || e <= p) return;
    std::string body = s.substr(p+1, e-p-1);
    std::stringstream ss(body); std::string line;
    while (std::getline(ss, line, ',')) {
        auto k1 = line.find('"'); if (k1==std::string::npos) continue;
        auto k2 = line.find('"', k1+1); if (k2==std::string::npos) continue;
        auto c = line.find(':', k2); if (c==std::string::npos) continue;
        auto v1 = line.find('"', c+1);
        std::string key = line.substr(k1+1, k2-k1-1);
        std::string val;
        if (v1 != std::string::npos) { auto v2 = line.find('"', v1+1); if (v2!=std::string::npos) val = line.substr(v1+1, v2-v1-1); }
        else {
            auto ds = line.find_first_of("-0123456789", c+1);
            auto de2 = line.find_last_of("0123456789");
            if (ds!=std::string::npos && de2!=std::string::npos && de2>=ds) val = line.substr(ds, de2-ds+1);
        }
        if (!key.empty() && !val.empty()) out[key]=val;
    }
}
static uint64_t parseU64(const std::string& v) {
    if (v.size()>2 && v[0]=='0' && (v[1]=='x'||v[1]=='X')) return strtoull(v.c_str(), nullptr, 16);
    return strtoull(v.c_str(), nullptr, 10);
}

static bool loadConfig(const std::string& path) {
    std::ifstream f(path); if (!f) return false;
    std::stringstream ss; ss << f.rdbuf(); std::string s = ss.str(); if (s.empty()) return false;
    std::lock_guard<std::mutex> lk(g_mtx);
    g_cfg.gamePackage = jsonGetStr(s, "game_package", g_cfg.gamePackage);
    g_cfg.targetLib = jsonGetStr(s, "target_lib", g_cfg.targetLib);
    g_cfg.maxMoney = (uint64_t)jsonGetInt(s, "max_money", (int)g_cfg.maxMoney);
    g_cfg.moneyIntervalMs = jsonGetInt(s, "money_write_interval_ms", g_cfg.moneyIntervalMs);
    g_cfg.moneyFreeze = jsonGetInt(s, "money_freeze", g_cfg.moneyFreeze?1:0) != 0;
    g_cfg.moneyValueScan = jsonGetInt(s, "money_value_scan", g_cfg.moneyValueScan?1:0) != 0;
    g_cfg.scanMaxRegions = jsonGetInt(s, "scan_max_regions", g_cfg.scanMaxRegions);
    g_cfg.scanMaxHits = jsonGetInt(s, "scan_max_hits", g_cfg.scanMaxHits);
    g_cfg.espDist = jsonGetFloat(s, "esp_max_distance", g_cfg.espDist);
    g_cfg.aimFov = jsonGetFloat(s, "aim_fov", g_cfg.aimFov);
    g_cfg.aimSmooth = jsonGetFloat(s, "aim_smooth", g_cfg.aimSmooth);
    std::unordered_map<std::string,std::string> offS, patS;
    parseFlatMap(s, "offsets", offS); parseFlatMap(s, "patterns", patS);
    for (auto& kv : offS) g_cfg.offsets[kv.first] = parseU64(kv.second);
    for (auto& kv : patS) g_cfg.patterns[kv.first] = kv.second;
    LOGI("config loaded: money=%llu freeze=%d scan=%d", (unsigned long long)g_cfg.maxMoney, g_cfg.moneyFreeze, g_cfg.moneyValueScan);
    return true;
}

static pid_t findPidByPkg(const std::string& pkg) {
    DIR* dir = opendir("/proc");
    if (!dir) return -1;
    struct dirent* de;
    while ((de = readdir(dir))) {
        if (de->d_type != DT_DIR) continue;
        if (!isdigit((unsigned char)de->d_name[0])) continue;
        char cmdPath[64]; snprintf(cmdPath, sizeof(cmdPath), "/proc/%s/cmdline", de->d_name);
        FILE* f = fopen(cmdPath, "r"); if (!f) continue;
        char buf[256] = {0}; fgets(buf, sizeof(buf), f); fclose(f);
        if (pkg == std::string(buf)) { pid_t pid = (pid_t)atoi(de->d_name); closedir(dir); return pid; }
    }
    closedir(dir); return -1;
}

static uint64_t findModuleBase(pid_t pid, const std::string& lib) {
    char mapsPath[64]; snprintf(mapsPath, sizeof(mapsPath), "/proc/%d/maps", pid);
    FILE* f = fopen(mapsPath, "r"); if (!f) return 0;
    char line[512]; uint64_t base = 0;
    while (fgets(line, sizeof(line), f)) {
        if (strstr(line, lib.c_str())) { unsigned long start=0; sscanf(line, "%lx-%*lx", &start); base=(uint64_t)start; break; }
    }
    fclose(f); return base;
}

static bool readMem(pid_t pid, uint64_t addr, void* out, size_t len) {
    struct iovec local{out, len}; struct iovec remote{(void*)addr, len};
    ssize_t n = process_vm_readv(pid, &local, 1, &remote, 1, 0);
    return n == (ssize_t)len;
}
static bool writeMem(pid_t pid, uint64_t addr, const void* data, size_t len) {
    struct iovec local{(void*)data, len}; struct iovec remote{(void*)addr, len};
    ssize_t n = process_vm_writev(pid, &local, 1, &remote, 1, 0);
    return n == (ssize_t)len;
}
template<typename T> static bool writeVal(uint64_t addr, T v) { return g_pid>0 && writeMem(g_pid, addr, &v, sizeof(T)); }
template<typename T> static bool readVal(uint64_t addr, T& v) { return g_pid>0 && readMem(g_pid, addr, &v, sizeof(T)); }

static std::vector<MemRegion> getWritableRegions(pid_t pid, int maxRegions) {
    std::vector<MemRegion> regs;
    char mapsPath[64]; snprintf(mapsPath, sizeof(mapsPath), "/proc/%d/maps", pid);
    FILE* f = fopen(mapsPath, "r"); if (!f) return regs;
    char line[512];
    while (fgets(line, sizeof(line), f) && (int)regs.size() < maxRegions) {
        unsigned long start=0, end=0; char perms[5]={0};
        if (sscanf(line, "%lx-%lx %4s", &start, &end, perms) < 3) continue;
        if (perms[1] != 'w') continue; // writable
        // skip special/dev/stack sometimes noisy; keep anon and heap and lib regions
        uint64_t sz = (uint64_t)(end-start);
        if (sz < 0x1000 || sz > 0x2000000) continue; // 4KB..32MB
        bool namedBad = strstr(line, "/dev/") || strstr(line, "loop") || strstr(line, "dalvik-zygote");
        if (namedBad) continue;
        regs.push_back({(uint64_t)start,(uint64_t)end,true});
    }
    fclose(f);
    return regs;
}

static void scanMoneyValues(pid_t pid, uint64_t maxMoney) {
    // scan writable regions for plausible money values (int32/int64/double) and freeze them to maxMoney
    std::vector<MemRegion> regs = getWritableRegions(pid, g_cfg.scanMaxRegions);
    std::vector<MoneyHit> hits;
    hits.reserve(256);
    const uint64_t target = maxMoney;
    const int32_t target32 = (target > 0x7fffffffULL) ? 0x7fffffff : (int32_t)target;
    const double targetD = (double)target;

    for (auto& r : regs) {
        uint64_t sz = r.end - r.start;
        std::vector<uint8_t> buf(sz);
        if (!readMem(pid, r.start, buf.data(), buf.size())) continue;
        // scan 4-byte aligned
        for (uint64_t off = 0; off + 8 <= buf.size(); off += 4) {
            if ((int)hits.size() >= g_cfg.scanMaxHits) break;
            // int64 exact max or common money range? we freeze to max; detect values that look like currency: 1000..maxMoney
            int64_t v64; memcpy(&v64, buf.data()+off, 8);
            uint64_t uv = (uint64_t)v64;
            if (uv >= 1000ULL && uv <= target && uv != target) {
                // heuristic: skip pointers-like very high entropy? keep simple
                hits.push_back({r.start+off, 8, uv});
                continue;
            }
            int32_t v32; memcpy(&v32, buf.data()+off, 4);
            if (v32 >= 1000 && (uint64_t)v32 <= target && (uint64_t)v32 != target) {
                hits.push_back({r.start+off, 4, (uint64_t)(uint32_t)v32});
                continue;
            }
            double vd; memcpy(&vd, buf.data()+off, 8);
            if (vd >= 1000.0 && vd <= targetD && vd != targetD) {
                uint64_t iv = (uint64_t)vd;
                if ((double)iv == vd) hits.push_back({r.start+off, 9, iv}); // 9 = double marker
            }
        }
        if ((int)hits.size() >= g_cfg.scanMaxHits) break;
    }

    if (!hits.empty()) {
        std::lock_guard<std::mutex> lk(g_hitsMtx);
        // merge unique addresses
        for (auto& h : hits) {
            bool exists=false;
            for (auto& e : g_moneyHits) if (e.addr==h.addr && e.size==h.size) { exists=true; break; }
            if (!exists) g_moneyHits.push_back(h);
        }
        if ((int)g_moneyHits.size() > g_cfg.scanMaxHits) g_moneyHits.resize(g_cfg.scanMaxHits);
        LOGI("money scan hits=%zu total=%zu", hits.size(), g_moneyHits.size());
    }
}

static void applyMoneyFreeze(pid_t pid) {
    std::vector<MoneyHit> copy;
    { std::lock_guard<std::mutex> lk(g_hitsMtx); copy = g_moneyHits; }
    if (copy.empty()) return;
    uint64_t maxMoney = g_cfg.maxMoney;
    int32_t max32 = (maxMoney > 0x7fffffffULL) ? 0x7fffffff : (int32_t)maxMoney;
    double maxD = (double)maxMoney;
    size_t ok=0;
    for (auto& h : copy) {
        bool w=false;
        if (h.size == 8) { uint64_t v=maxMoney; w = writeMem(pid, h.addr, &v, 8); }
        else if (h.size == 4) { int32_t v=max32; w = writeMem(pid, h.addr, &v, 4); }
        else if (h.size == 9) { double v=maxD; w = writeMem(pid, h.addr, &v, 8); }
        if (w) ok++;
    }
    if (ok) LOGI("money freeze applied ok=%zu/%zu", ok, copy.size());
}

static void applyOffsetMoney(uint64_t base) {
    static const char* keys[] = {"local_money","wallet_money","money","coins","cash","gold","currency","player_money"};
    for (auto k : keys) {
        auto it = g_cfg.offsets.find(k);
        if (it == g_cfg.offsets.end() || !it->second) continue;
        uint64_t addr = base + it->second;
        writeVal<uint64_t>(addr, g_cfg.maxMoney);
        writeVal<int32_t>(addr, (int32_t)std::min<uint64_t>(g_cfg.maxMoney, 0x7fffffffULL));
        writeVal<double>(addr, (double)g_cfg.maxMoney);
    }
}

static void workerLoop() {
    while (g_running.load()) {
        g_tick.fetch_add(1);
        pid_t pid = findPidByPkg(g_cfg.gamePackage);
        if (pid <= 0) {
            g_pid = -1; g_base = 0;
            { std::lock_guard<std::mutex> lk(g_mtx); g_status = "aguardando jogo: " + g_cfg.gamePackage; }
            std::this_thread::sleep_for(std::chrono::milliseconds(1500));
            continue;
        }
        g_pid = pid;
        uint64_t base = findModuleBase(pid, g_cfg.targetLib);
        if (base == 0) {
            g_base = 0;
            { std::lock_guard<std::mutex> lk(g_mtx); g_status = "jogo achado, lib nao encontrada: " + g_cfg.targetLib; }
            std::this_thread::sleep_for(std::chrono::milliseconds(1500));
            continue;
        }
        g_base = base;
        {
            char buf[160];
            std::lock_guard<std::mutex> hk(g_hitsMtx);
            snprintf(buf, sizeof(buf), "ativo pid=%d base=0x%llx hits=%zu", pid, (unsigned long long)base, g_moneyHits.size());
            std::lock_guard<std::mutex> lk(g_mtx); g_status = buf;
        }

        if (g_money.load()) {
            applyOffsetMoney(base);
            uint64_t now = nowMs();
            if (g_cfg.moneyValueScan && (now - g_lastScanMs > 8000 || g_moneyHits.empty())) {
                g_lastScanMs = now;
                scanMoneyValues(pid, g_cfg.maxMoney);
            }
            if (g_cfg.moneyFreeze) applyMoneyFreeze(pid);
        }

        if (g_speed.load()) {
            auto it = g_cfg.offsets.find("player_speed");
            if (it != g_cfg.offsets.end() && it->second) writeVal<float>(base + it->second, 12.0f);
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(std::max(100, g_cfg.moneyIntervalMs)));
    }
    std::lock_guard<std::mutex> lk(g_mtx); g_status = "parado";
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
    { std::lock_guard<std::mutex> lk(g_mtx); g_status = "engine iniciada"; }
    LOGI("initEngine pkg=%s lib=%s cfg=%s", g_cfg.gamePackage.c_str(), g_cfg.targetLib.c_str(), g_cfgPath.c_str());
    return JNI_TRUE;
}

JNIEXPORT void JNICALL
Java_com_zeronex_riorise_NativeBridge_setFeature(JNIEnv* env, jclass, jstring keyJ, jboolean enabled) {
    std::string key = jstr(env, keyJ);
    bool v = enabled == JNI_TRUE;
    if (key == "money") { g_money.store(v); if (v) { std::lock_guard<std::mutex> lk(g_hitsMtx); g_moneyHits.clear(); g_lastScanMs = 0; } }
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
    if (key == "money_freeze") g_cfg.moneyFreeze = value != 0;
    if (key == "money_value_scan") g_cfg.moneyValueScan = value != 0;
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
    std::lock_guard<std::mutex> lk(g_hitsMtx);
    g_moneyHits.clear(); g_lastScanMs = 0;
}

JNIEXPORT void JNICALL
Java_com_zeronex_riorise_NativeBridge_tick(JNIEnv*, jclass) { g_tick.fetch_add(1); }

JNIEXPORT void JNICALL
Java_com_zeronex_riorise_NativeBridge_shutdown(JNIEnv*, jclass) {
    g_running.store(false);
    std::lock_guard<std::mutex> lk(g_mtx);
    g_status = "parado";
}

} // extern "C"
