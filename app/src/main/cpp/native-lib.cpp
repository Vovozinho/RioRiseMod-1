#include <jni.h>
#include <string>
#include <atomic>
#include <thread>
#include <mutex>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <algorithm>
#include <cstdint>
#include <cmath>
#include <dirent.h>
#include <unistd.h>
#include <sys/uio.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <android/log.h>
#include <cstdio>
#include <cstring>
#include <cerrno>
#include <sys/mman.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "RioRiseMod", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "RioRiseMod", __VA_ARGS__)

static std::atomic<bool> g_running{false};
static std::thread g_worker;
static std::mutex g_mtx;

static std::atomic<bool> g_money{false};
static std::atomic<bool> g_aimbot{false};
static std::atomic<bool> g_esp{false};
static std::atomic<bool> g_speed{false};
static std::atomic<bool> g_god{false};
static std::atomic<bool> g_noclip{false};
static std::atomic<bool> g_fly{false};
static std::atomic<bool> g_recoil{false};
static std::atomic<bool> g_teleport{false};
static std::atomic<bool> g_highjump{false};
static std::atomic<bool> g_floatmode{false};
static std::atomic<bool> g_freeze{false};

static std::atomic<int> g_maxMoney{999999999};
static std::atomic<int> g_moneyInterval{200};
static std::atomic<int> g_aimFov{120};
static std::atomic<int> g_flySpeed{25};
static std::atomic<int> g_runSpeed{15};
static std::atomic<bool> g_moneyFreeze{true};

struct MoneyHit { uintptr_t addr; uint8_t size; uint8_t kind; }; // kind: 0=i32 1=i64 2=f32 3=f64
static std::vector<MoneyHit> g_moneyHits;
static std::mutex g_hitsMtx;
static std::atomic<long long> g_targetMoney{0};
static std::string g_status = "idle";
static std::string g_pkg = "com.rio.rise";
static std::string g_lib = "libil2cpp.so";
static std::string g_cfgPath;
static pid_t g_pid = -1;
static std::unordered_map<std::string, uint64_t> g_offsets;
static std::unordered_map<std::string, std::string> g_patterns;

static int jsonGetInt(const std::string& s, const char* key, int def) {
    std::string k = std::string("\"") + key + "\"";
    auto p = s.find(k); if (p == std::string::npos) return def;
    p = s.find(':', p); if (p == std::string::npos) return def;
    ++p; while (p < s.size() && (s[p]==' '||s[p]=='\t'||s[p]=='\n'||s[p]=='\r')) ++p;
    bool neg=false; if (p<s.size() && s[p]=='-'){neg=true;++p;}
    if (p>=s.size() || !(isdigit((unsigned char)s[p]))) { if (s.compare(p,4,"true")==0) return 1; if (s.compare(p,5,"false")==0) return 0; return def; }
    long long v=0; while (p<s.size() && isdigit((unsigned char)s[p])) { v = v*10 + (s[p]-'0'); ++p; }
    return (int)(neg?-v:v);
}
static std::string jsonGetStr(const std::string& s, const char* key, const std::string& def) {
    std::string k = std::string("\"") + key + "\"";
    auto p = s.find(k); if (p == std::string::npos) return def;
    p = s.find(':', p); if (p == std::string::npos) return def;
    p = s.find('"', p); if (p == std::string::npos) return def;
    auto e = s.find('"', p+1); if (e == std::string::npos) return def;
    return s.substr(p+1, e-p-1);
}
static void parseOffsets(const std::string& s) {
    auto b = s.find("\"offsets\""); if (b==std::string::npos) return;
    b = s.find('{', b); auto e = s.find('}', b); if (b==std::string::npos||e==std::string::npos) return;
    std::string blk = s.substr(b+1, e-b-1);
    std::istringstream iss(blk); std::string line;
    while (std::getline(iss, line)) {
        auto q1=line.find('"'); if(q1==std::string::npos) continue;
        auto q2=line.find('"',q1+1); if(q2==std::string::npos) continue;
        std::string key=line.substr(q1+1,q2-q1-1);
        auto col=line.find(':',q2); if(col==std::string::npos) continue;
        auto v1=line.find('"',col); if(v1==std::string::npos) continue;
        auto v2=line.find('"',v1+1); if(v2==std::string::npos) continue;
        std::string val=line.substr(v1+1,v2-v1-1);
        uint64_t off=0;
        if (val.rfind("0x",0)==0||val.rfind("0X",0)==0) off=strtoull(val.c_str()+2,nullptr,16);
        else off=strtoull(val.c_str(),nullptr,10);
        g_offsets[key]=off;
    }
}
static void parsePatterns(const std::string& s) {
    auto b = s.find("\"patterns\""); if (b==std::string::npos) return;
    b = s.find('{', b); auto e = s.find('}', b); if (b==std::string::npos||e==std::string::npos) return;
    std::string blk = s.substr(b+1, e-b-1);
    std::istringstream iss(blk); std::string line;
    while (std::getline(iss, line)) {
        auto q1=line.find('"'); if(q1==std::string::npos) continue;
        auto q2=line.find('"',q1+1); if(q2==std::string::npos) continue;
        std::string key=line.substr(q1+1,q2-q1-1);
        auto col=line.find(':',q2); if(col==std::string::npos) continue;
        auto v1=line.find('"',col); if(v1==std::string::npos) continue;
        auto v2=line.find('"',v1+1); if(v2==std::string::npos) continue;
        g_patterns[key]=line.substr(v1+1,v2-v1-1);
    }
}

static bool loadConfig(const std::string& path) {
    std::ifstream f(path);
    if (!f) return false;
    std::stringstream ss; ss << f.rdbuf();
    std::string s = ss.str();
    if (s.empty()) return false;
    std::lock_guard<std::mutex> lk(g_mtx);
    g_pkg = jsonGetStr(s, "game_package", g_pkg);
    g_lib = jsonGetStr(s, "target_lib", g_lib);
    g_maxMoney.store(jsonGetInt(s, "max_money", g_maxMoney.load()));
    g_moneyInterval.store(jsonGetInt(s, "money_write_interval_ms", g_moneyInterval.load()));
    g_moneyFreeze.store(jsonGetInt(s, "money_freeze", 1) != 0);
    g_aimFov.store(jsonGetInt(s, "aim_fov", g_aimFov.load()));
    parseOffsets(s);
    parsePatterns(s);
    g_cfgPath = path;
    return true;
}

static pid_t findPid(const std::string& pkg) {
    DIR* dir = opendir("/proc");
    if (!dir) return -1;
    struct dirent* de;
    while ((de = readdir(dir))) {
        if (de->d_type != DT_DIR) continue;
        char* end=nullptr; long pid=strtol(de->d_name,&end,10);
        if (!end || *end!='\0') continue;
        char cmd[256]; snprintf(cmd,sizeof(cmd),"/proc/%ld/cmdline",pid);
        FILE* f=fopen(cmd,"r"); if(!f) continue;
        char buf[256]={0}; fread(buf,1,sizeof(buf)-1,f); fclose(f);
        if (pkg == buf) { closedir(dir); return (pid_t)pid; }
    }
    closedir(dir); return -1;
}

struct MemRegion { uintptr_t start,end; bool writable; };
static std::vector<MemRegion> getRegions(pid_t pid) {
    std::vector<MemRegion> out;
    char mapsPath[64]; snprintf(mapsPath,sizeof(mapsPath),"/proc/%d/maps",pid);
    FILE* f=fopen(mapsPath,"r"); if(!f) return out;
    char line[512];
    while (fgets(line,sizeof(line),f)) {
        unsigned long start=0,end=0; char perms[5]={0};
        int off=0;
        // parse start-end perms
        char* dash=strchr(line,'-'); if(!dash) continue;
        *dash='\0';
        start=strtoul(line,nullptr,16);
        char* rest=dash+1;
        char* sp=strchr(rest,' '); if(!sp) continue;
        *sp='\0';
        end=strtoul(rest,nullptr,16);
        char* pstr=sp+1;
        if (pstr[0]!='r') continue;
        bool w = (pstr[1]=='w');
        // filter: anon/heap or rw anonymous regions; skip special dev
        std::string l(line); // line was mutated, rebuild check on original tail not easy; use rest of pstr
        std::string full(sp+1);
        bool isAnon = (full.find("[anon")!=std::string::npos) || (full.find("[heap]")!=std::string::npos);
        bool noPath = true;
        // check if there's a pathname
        // find 5th field
        int spaces=0; char* c=sp+1;
        while(*c && spaces<5){ if(*c==' '){spaces++; while(*c==' ')c++;} else c++; }
        if (*c && *c!='\n' && *c!='\r') noPath=false;
        if (!w) continue;
        if (!isAnon && !noPath) continue;
        if (end<=start) continue;
        size_t sz=end-start;
        if (sz > 64*1024*1024) continue; // skip huge
        out.push_back({(uintptr_t)start,(uintptr_t)end,w});
    }
    fclose(f);
    return out;
}

static bool readMem(pid_t pid, uintptr_t addr, void* buf, size_t sz) {
    struct iovec local{buf,sz};
    struct iovec remote{(void*)addr,sz};
    ssize_t n = process_vm_readv(pid,&local,1,&remote,1,0);
    return n == (ssize_t)sz;
}
static bool writeMem(pid_t pid, uintptr_t addr, const void* buf, size_t sz) {
    struct iovec local{(void*)buf,sz};
    struct iovec remote{(void*)addr,sz};
    ssize_t n = process_vm_writev(pid,&local,1,&remote,1,0);
    return n == (ssize_t)sz;
}

static void scanMoneyValue(long long value) {
    pid_t pid = g_pid; if (pid<=0) pid=findPid(g_pkg);
    if (pid<=0) { std::lock_guard<std::mutex> lk(g_mtx); g_status="jogo nao encontrado"; return; }
    g_pid = pid;
    auto regions = getRegions(pid);
    std::vector<MoneyHit> hits;
    hits.reserve(4096);
    const size_t chunkSz = 256*1024;
    std::vector<uint8_t> buf(chunkSz);
    int32_t v32 = (int32_t)value;
    int64_t v64 = (int64_t)value;
    float vf = (float)value;
    double vd = (double)value;
    for (auto& r : regions) {
        for (uintptr_t a=r.start; a < r.end; a += chunkSz - 8) {
            size_t toRead = std::min(chunkSz, (size_t)(r.end - a));
            if (!readMem(pid,a,buf.data(),toRead)) continue;
            for (size_t i=0; i+8 <= toRead; i+=4) {
                int32_t i32; memcpy(&i32, buf.data()+i, 4);
                if (i32 == v32) hits.push_back({a+i,4,0});
                float f32; memcpy(&f32, buf.data()+i, 4);
                if (std::isfinite(f32) && fabsf(f32 - vf) < 0.5f && vf > 1.0f) {
                    // avoid duplicates at same addr
                    if (hits.empty() || hits.back().addr != a+i) hits.push_back({a+i,4,2});
                }
                if (i+8 <= toRead) {
                    int64_t i64; memcpy(&i64, buf.data()+i, 8);
                    if (i64 == v64) hits.push_back({a+i,8,1});
                    double d64; memcpy(&d64, buf.data()+i, 8);
                    if (std::isfinite(d64) && fabs(d64 - vd) < 0.5 && vd > 1.0) hits.push_back({a+i,8,3});
                }
                if (hits.size() > 200000) goto done;
            }
        }
    }
    done:
    // dedupe by addr
    std::sort(hits.begin(), hits.end(), [](auto&a,auto&b){return a.addr<b.addr;});
    hits.erase(std::unique(hits.begin(), hits.end(), [](auto&a,auto&b){return a.addr==b.addr;}), hits.end());
    {
        std::lock_guard<std::mutex> lk(g_hitsMtx);
        g_moneyHits = std::move(hits);
    }
    std::lock_guard<std::mutex> lk(g_mtx);
    g_status = "scan: " + std::to_string(g_moneyHits.size()) + " hits para " + std::to_string(value);
    LOGI("money scan %lld -> %zu hits", (long long)value, g_moneyHits.size());
}

static void refineMoneyValue(long long value) {
    pid_t pid = g_pid; if (pid<=0) { scanMoneyValue(value); return; }
    std::vector<MoneyHit> old;
    { std::lock_guard<std::mutex> lk(g_hitsMtx); old = g_moneyHits; }
    if (old.empty()) { scanMoneyValue(value); return; }
    std::vector<MoneyHit> refined;
    for (auto& h : old) {
        uint8_t buf[8]={0};
        if (!readMem(pid, h.addr, buf, h.size)) continue;
        bool match=false;
        if (h.kind==0){ int32_t v; memcpy(&v,buf,4); match=(v==(int32_t)value); }
        else if (h.kind==1){ int64_t v; memcpy(&v,buf,8); match=(v==(int64_t)value); }
        else if (h.kind==2){ float v; memcpy(&v,buf,4); match=(std::isfinite(v)&&fabsf(v-(float)value)<0.6f); }
        else if (h.kind==3){ double v; memcpy(&v,buf,8); match=(std::isfinite(v)&&fabs(v-(double)value)<0.6); }
        if (match) refined.push_back(h);
    }
    {
        std::lock_guard<std::mutex> lk(g_hitsMtx);
        g_moneyHits = std::move(refined);
    }
    std::lock_guard<std::mutex> lk(g_mtx);
    g_status = "refine: " + std::to_string(g_moneyHits.size()) + " hits para " + std::to_string(value);
}

static void freezeMoney() {
    pid_t pid = g_pid; if (pid<=0) return;
    long long val = g_maxMoney.load();
    std::vector<MoneyHit> hits;
    { std::lock_guard<std::mutex> lk(g_hitsMtx); hits = g_moneyHits; }
    int ok=0;
    for (auto& h : hits) {
        bool w=false;
        if (h.kind==0){ int32_t v=(int32_t)val; w=writeMem(pid,h.addr,&v,4); }
        else if (h.kind==1){ int64_t v=(int64_t)val; w=writeMem(pid,h.addr,&v,8); }
        else if (h.kind==2){ float v=(float)val; w=writeMem(pid,h.addr,&v,4); }
        else if (h.kind==3){ double v=(double)val; w=writeMem(pid,h.addr,&v,8); }
        if (w) ok++;
    }
    if (!hits.empty()) {
        std::lock_guard<std::mutex> lk(g_mtx);
        g_status = "money on | hits=" + std::to_string(hits.size()) + " ok=" + std::to_string(ok) + " val=" + std::to_string(val);
    }
}

static void applyOffsetsFallback() {
    pid_t pid = g_pid; if (pid<=0) return;
    // try to find lib base and apply known offsets
    char mapsPath[64]; snprintf(mapsPath,sizeof(mapsPath),"/proc/%d/maps",pid);
    FILE* f=fopen(mapsPath,"r"); if(!f) return;
    char line[512]; uintptr_t base=0;
    while (fgets(line,sizeof(line),f)) {
        if (g_lib.empty() || strstr(line, g_lib.c_str())) {
            unsigned long saddr=strtoul(line,nullptr,16);
            if (strstr(line,"r-xp") || strstr(line,"r--p")) { base=(uintptr_t)saddr; break; }
        }
    }
    fclose(f);
    if (!base) return;
    uint64_t val = (uint64_t)g_maxMoney.load();
    auto tryWrite = [&](const char* name){
        auto it=g_offsets.find(name);
        if (it!=g_offsets.end() && it->second) {
            uint64_t v=val; writeMem(pid, base + it->second, &v, 8);
            int32_t v32=(int32_t)val; writeMem(pid, base + it->second, &v32, 4);
        }
    };
    tryWrite("local_money");
    tryWrite("wallet_money");
    tryWrite("money");
    tryWrite("coins");
    tryWrite("cash");
}

static void workerLoop() {
    LOGI("worker started");
    while (g_running.load()) {
        pid_t pid = findPid(g_pkg);
        if (pid != g_pid) {
            g_pid = pid;
            if (pid > 0) { std::lock_guard<std::mutex> lk(g_mtx); g_status = "jogo encontrado pid=" + std::to_string(pid); }
        }
        if (pid <= 0) {
            { std::lock_guard<std::mutex> lk(g_mtx); g_status = "aguardando " + g_pkg; }
            std::this_thread::sleep_for(std::chrono::milliseconds(1500));
            continue;
        }
        if (g_money.load()) {
            freezeMoney();
            applyOffsetsFallback();
        }
        // god/recoil/speed/fly/noclip/highjump/float/aimbot/esp/freeze are toggled; their real effect depends on offsets/patterns.
        // We still keep loop alive and status informative.
        int interval = g_moneyInterval.load();
        if (interval < 100) interval = 100;
        std::this_thread::sleep_for(std::chrono::milliseconds(interval));
    }
    LOGI("worker stopped");
}

static std::string featStatus() {
    std::string s;
    s += g_money.load()?"money:on ":"money:off ";
    s += "hits=" + std::to_string((int)({ std::lock_guard<std::mutex> lk(g_hitsMtx); return g_moneyHits.size(); }()));
    s += " val=" + std::to_string(g_maxMoney.load());
    return s;
}

// JNI
extern "C" {

JNIEXPORT jboolean JNICALL
Java_com_zeronex_riorise_NativeBridge_initEngine(JNIEnv* env, jclass, jstring pkg, jstring lib, jstring cfg) {
    const char* p = pkg?env->GetStringUTFChars(pkg,nullptr):nullptr;
    const char* l = lib?env->GetStringUTFChars(lib,nullptr):nullptr;
    const char* c = cfg?env->GetStringUTFChars(cfg,nullptr):nullptr;
    { std::lock_guard<std::mutex> lk(g_mtx);
      if(p) g_pkg=p; if(l) g_lib=l; if(c) g_cfgPath=c; }
    if (c) loadConfig(c);
    if (p) env->ReleaseStringUTFChars(pkg,p);
    if (l) env->ReleaseStringUTFChars(lib,l);
    if (c) env->ReleaseStringUTFChars(cfg,c);
    if (!g_running.exchange(true)) {
        g_worker = std::thread(workerLoop);
        g_worker.detach();
    }
    return JNI_TRUE;
}

static void setBool(const char* k, bool v) {
    if(!k) return;
    std::string key(k);
    if(key=="money"||key=="money_infinite") g_money.store(v);
    else if(key=="aimbot"||key=="aim_assist") g_aimbot.store(v);
    else if(key=="esp"||key=="name_esp") g_esp.store(v);
    else if(key=="speed"||key=="run_speed") g_speed.store(v);
    else if(key=="god"||key=="god_mode") g_god.store(v);
    else if(key=="noclip"||key=="no_clip") g_noclip.store(v);
    else if(key=="fly"||key=="fly_mode") g_fly.store(v);
    else if(key=="recoil"||key=="no_recoil") g_recoil.store(v);
    else if(key=="teleport"||key=="tp_click") g_teleport.store(v);
    else if(key=="highjump"||key=="high_jump") g_highjump.store(v);
    else if(key=="float"||key=="float_mode") g_floatmode.store(v);
    else if(key=="freeze"||key=="freeze_entities") g_freeze.store(v);
    else if(key=="money_freeze") g_moneyFreeze.store(v);
}

JNIEXPORT void JNICALL
Java_com_zeronex_riorise_NativeBridge_setFeature(JNIEnv* env, jclass, jstring key, jboolean enabled) {
    const char* k = key?env->GetStringUTFChars(key,nullptr):nullptr;
    setBool(k, enabled==JNI_TRUE);
    if (k) env->ReleaseStringUTFChars(key,k);
}

JNIEXPORT void JNICALL
Java_com_zeronex_riorise_NativeBridge_setInt(JNIEnv* env, jclass, jstring key, jint value) {
    const char* k = key?env->GetStringUTFChars(key,nullptr):nullptr;
    if (k) {
        std::string keyS(k);
        if (keyS=="max_money") g_maxMoney.store((int)value);
        else if (keyS=="money_write_interval_ms") g_moneyInterval.store((int)value);
        else if (keyS=="aim_fov") g_aimFov.store((int)value);
        else if (keyS=="fly_speed") g_flySpeed.store((int)value);
        else if (keyS=="run_speed") g_runSpeed.store((int)value);
        env->ReleaseStringUTFChars(key,k);
    }
}

JNIEXPORT void JNICALL
Java_com_zeronex_riorise_NativeBridge_setFloat(JNIEnv* env, jclass, jstring key, jfloat value) {
    const char* k = key?env->GetStringUTFChars(key,nullptr):nullptr;
    if (k) {
        std::string keyS(k);
        if (keyS=="aim_fov") g_aimFov.store((int)value);
        env->ReleaseStringUTFChars(key,k);
    }
}

JNIEXPORT jstring JNICALL
Java_com_zeronex_riorise_NativeBridge_getStatus(JNIEnv* env, jclass) {
    std::string s;
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        s = g_status;
    }
    s += " | " + featStatus();
    return env->NewStringUTF(s.c_str());
}

JNIEXPORT void JNICALL
Java_com_zeronex_riorise_NativeBridge_reloadConfig(JNIEnv* env, jclass, jstring cfg) {
    const char* c = cfg?env->GetStringUTFChars(cfg,nullptr):nullptr;
    if (c) { loadConfig(c); env->ReleaseStringUTFChars(cfg,c); }
}

JNIEXPORT void JNICALL
Java_com_zeronex_riorise_NativeBridge_tick(JNIEnv*, jclass) { /* loop handles */ }

JNIEXPORT void JNICALL
Java_com_zeronex_riorise_NativeBridge_shutdown(JNIEnv*, jclass) {
    g_running.store(false);
    std::lock_guard<std::mutex> lk(g_mtx);
    g_status = "parado";
}

JNIEXPORT void JNICALL
Java_com_zeronex_riorise_NativeBridge_scanMoney(JNIEnv*, jclass, jlong value) {
    g_targetMoney.store((long long)value);
    std::vector<MoneyHit> old;
    { std::lock_guard<std::mutex> lk(g_hitsMtx); old = g_moneyHits; }
    if (old.empty()) scanMoneyValue((long long)value);
    else refineMoneyValue((long long)value);
}

JNIEXPORT void JNICALL
Java_com_zeronex_riorise_NativeBridge_captureMoney(JNIEnv*, jclass, jlong value) {
    g_targetMoney.store((long long)value);
    scanMoneyValue((long long)value);
}

}