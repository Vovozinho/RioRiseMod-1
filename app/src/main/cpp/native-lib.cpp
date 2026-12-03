#include <jni.h>
#include <android/log.h>
#include <atomic>
#include <thread>
#include <mutex>
#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <cstdint>
#include <cmath>
#include <cstring>
#include <dirent.h>
#include <unistd.h>
#include <sys/uio.h>
#include <fcntl.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "RioRiseMod", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "RioRiseMod", __VA_ARGS__)

static std::atomic<bool> g_running{false};
static std::thread g_thread;
static std::mutex g_mtx;
static std::string g_pkg = "com.rio.rise";
static std::string g_lib = "libil2cpp.so";
static std::string g_cfgPath;
static std::string g_status = "idle";
static pid_t g_pid = -1;
static uintptr_t g_base = 0;

static std::unordered_map<std::string, bool> g_feat;
static std::unordered_map<std::string, int> g_int;
static std::unordered_map<std::string, float> g_flt;

static std::atomic<long long> g_moneyTarget{999999999LL};
static std::atomic<bool> g_moneyFreeze{false};
static std::vector<uintptr_t> g_moneyHits;
static std::vector<uint8_t> g_moneyOrig;
static int g_moneyType = 0; // 1=i32 2=i64 3=double
static long long g_moneyLastScan = 0;

struct MemRegion { uintptr_t start, end; char perms[5]; std::string path; };

static std::string readFile(const std::string& path) {
    std::ifstream f(path);
    std::stringstream ss; ss << f.rdbuf(); return ss.str();
}

static long long nowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

static pid_t findPid(const std::string& pkg) {
    DIR* d = opendir("/proc");
    if (!d) return -1;
    dirent* e;
    pid_t found = -1;
    while ((e = readdir(d))) {
        if (e->d_type != DT_DIR) continue;
        char* endp = nullptr;
        long pid = strtol(e->d_name, &endp, 10);
        if (!endp || *endp) continue;
        std::string cmd = readFile("/proc/" + std::to_string(pid) + "/cmdline");
        if (!cmd.empty() && cmd.c_str() == pkg) { found = (pid_t)pid; break; }
        // cmdline can contain nulls
        if (cmd.size() >= pkg.size() && cmd.compare(0, pkg.size(), pkg) == 0 && (cmd.size()==pkg.size() || cmd[pkg.size()]=='\0')) { found=(pid_t)pid; break; }
    }
    closedir(d);
    return found;
}

static std::vector<MemRegion> readMaps(pid_t pid) {
    std::vector<MemRegion> out;
    std::ifstream f("/proc/" + std::to_string(pid) + "/maps");
    std::string line;
    while (std::getline(f, line)) {
        MemRegion r{}; char pathBuf[512] = {0};
        unsigned long start=0,end=0,off=0; char perms[5]={0}; char dev[32]={0}; unsigned long inode=0;
        int n = sscanf(line.c_str(), "%lx-%lx %4s %lx %31s %lu %511[^\n]", &start,&end,perms,&off,dev,&inode,pathBuf);
        if (n < 4) continue;
        r.start=start; r.end=end; memcpy(r.perms, perms, 4); r.perms[4]=0;
        if (n >= 7) { while(pathBuf[0]==' '||pathBuf[0]=='\t') memmove(pathBuf,pathBuf+1,strlen(pathBuf)); r.path=pathBuf; }
        out.push_back(r);
    }
    return out;
}

static uintptr_t findModuleBase(pid_t pid, const std::string& name) {
    auto maps = readMaps(pid);
    for (auto& m: maps) {
        if (m.path.find(name) != std::string::npos) return m.start;
    }
    return 0;
}

static bool rpm(pid_t pid, uintptr_t addr, void* buf, size_t len) {
    struct iovec local{buf,len}, remote{(void*)addr,len};
    ssize_t n = process_vm_readv(pid, &local, 1, &remote, 1, 0);
    return n == (ssize_t)len;
}
static bool wpm(pid_t pid, uintptr_t addr, const void* buf, size_t len) {
    struct iovec local{(void*)buf,len}, remote{(void*)addr,len};
    ssize_t n = process_vm_writev(pid, &local, 1, &remote, 1, 0);
    return n == (ssize_t)len;
}

template<typename T> bool readVal(pid_t pid, uintptr_t addr, T& out) { return rpm(pid, addr, &out, sizeof(T)); }
template<typename T> bool writeVal(pid_t pid, uintptr_t addr, const T& v) { return wpm(pid, addr, &v, sizeof(T)); }

static bool isWritableRegion(const MemRegion& r) {
    if (r.perms[0] != 'r' || r.perms[1] != 'w') return false;
    if (r.path.find("/dev/") != std::string::npos) return false;
    if (r.path.find(".so") != std::string::npos) return false;
    // prefer anon/heap/[heap]/[anon:libc_malloc] etc
    if (r.path.empty()) return true;
    if (r.path.find("[heap]")!=std::string::npos) return true;
    if (r.path.find("[anon")!=std::string::npos) return true;
    return false;
}

static void clearMoney() {
    g_moneyHits.clear();
    g_moneyOrig.clear();
    g_moneyType = 0;
}

static void scanMoneyValue(long long value) {
    std::lock_guard<std::mutex> lk(g_mtx);
    clearMoney();
    if (g_pid <= 0) return;
    auto maps = readMaps(g_pid);
    std::vector<uintptr_t> hits;
    int type = 0;
    const size_t maxHits = 64;
    for (auto& r: maps) {
        if (!isWritableRegion(r)) continue;
        size_t size = r.end - r.start;
        if (size == 0 || size > 8*1024*1024) continue;
        std::vector<uint8_t> buf(size);
        if (!rpm(g_pid, r.start, buf.data(), size)) continue;
        // i32
        if (value >= INT32_MIN && value <= INT32_MAX) {
            int32_t v32 = (int32_t)value;
            for (size_t i=0; i+4<=size; i+=4) {
                int32_t cur; memcpy(&cur, buf.data()+i, 4);
                if (cur == v32) { hits.push_back(r.start+i); if (hits.size()>=maxHits) break; }
            }
            if (!hits.empty()) { type=1; break; }
        }
        // i64
        for (size_t i=0; i+8<=size; i+=4) {
            int64_t cur; memcpy(&cur, buf.data()+i, 8);
            if (cur == (int64_t)value) { hits.push_back(r.start+i); if (hits.size()>=maxHits) break; }
        }
        if (!hits.empty()) { type=2; break; }
        // double
        double dv = (double)value;
        for (size_t i=0; i+8<=size; i+=4) {
            double cur; memcpy(&cur, buf.data()+i, 8);
            if (std::fabs(cur - dv) < 0.5) { hits.push_back(r.start+i); if (hits.size()>=maxHits) break; }
        }
        if (!hits.empty()) { type=3; break; }
    }
    g_moneyHits = hits;
    g_moneyType = type;
    g_moneyOrig.assign(hits.size()*8, 0);
    for (size_t i=0;i<hits.size();i++) {
        size_t sz = (type==1)?4:8;
        rpm(g_pid, hits[i], g_moneyOrig.data()+i*8, sz);
    }
    LOGI("money scan value=%lld hits=%zu type=%d", value, hits.size(), type);
}

static void refineMoneyValue(long long value) {
    std::lock_guard<std::mutex> lk(g_mtx);
    if (g_moneyHits.empty() || g_moneyType==0 || g_pid<=0) { /* fallback to scan */ }
    if (g_moneyHits.empty()) { return; }
    std::vector<uintptr_t> kept;
    for (auto addr: g_moneyHits) {
        bool ok=false;
        if (g_moneyType==1) { int32_t cur; if(readVal(g_pid,addr,cur)) ok = (cur==(int32_t)value); }
        else if (g_moneyType==2) { int64_t cur; if(readVal(g_pid,addr,cur)) ok = (cur==(int64_t)value); }
        else if (g_moneyType==3) { double cur; if(readVal(g_pid,addr,cur)) ok = (std::fabs(cur-(double)value)<0.5); }
        if (ok) kept.push_back(addr);
    }
    if (!kept.empty()) {
        g_moneyHits = kept;
        g_moneyOrig.assign(kept.size()*8,0);
        for(size_t i=0;i<kept.size();i++){ size_t sz=(g_moneyType==1)?4:8; rpm(g_pid,kept[i],g_moneyOrig.data()+i*8,sz); }
    }
    LOGI("money refine value=%lld kept=%zu", value, g_moneyHits.size());
}

static void freezeMoney() {
    std::vector<uintptr_t> hits; int type=0; long long target=0; pid_t pid;
    { std::lock_guard<std::mutex> lk(g_mtx); hits=g_moneyHits; type=g_moneyType; target=g_moneyTarget.load(); pid=g_pid; }
    if (pid<=0) return;
    if (hits.empty()) {
        long long t = nowMs();
        if (t - g_moneyLastScan > 3000) { g_moneyLastScan=t; scanMoneyValue(target); }
        return;
    }
    for (auto addr: hits) {
        if (type==1) { int32_t v=(int32_t)std::max(-2147483647LL,std::min(2147483647LL,target)); writeVal(pid,addr,v); }
        else if (type==2) { int64_t v=(int64_t)target; writeVal(pid,addr,v); }
        else if (type==3) { double v=(double)target; writeVal(pid,addr,v); }
    }
}

static void restoreMoney() {
    std::lock_guard<std::mutex> lk(g_mtx);
    if (g_pid<=0 || g_moneyHits.empty() || g_moneyType==0) return;
    size_t sz = (g_moneyType==1)?4:8;
    for (size_t i=0;i<g_moneyHits.size();i++) {
        wpm(g_pid, g_moneyHits[i], g_moneyOrig.data()+i*8, sz);
    }
}

// Generic offset writer: read offsets from config as hex/dec strings in g_int/g_flt maps is limited;
// we support a simple convention: config loader fills g_int["money_off_0"..] not implemented here.
// Instead implement applyFeaturePatches: for speed/god/noclip/fly/aim we try configured offset chains.
struct PatchDef { std::string key; std::vector<uintptr_t> offsets; uint32_t type; double value; bool on; };
static std::vector<PatchDef> g_patches;
static std::string g_cfgRaw;

static long long parseNum(const std::string& s) {
    std::string t; for(char c:s) if(!isspace((unsigned char)c)&&c!='"') t.push_back(c);
    if (t.empty()) return 0;
    try { if (t.size()>2 && t[0]=='0' && (t[1]=='x'||t[1]=='X')) return std::stoll(t,nullptr,16); return std::stoll(t); }
    catch(...) { return 0; }
}
static double parseDbl(const std::string& s) {
    std::string t; for(char c:s) if(!isspace((unsigned char)c)&&c!='"') t.push_back(c);
    if(t.empty()) return 0; try { return std::stod(t); } catch(...) { return 0; }
}

// tiny JSON helpers (flat enough for our config)
static std::string jsonGetObj(const std::string& src, const std::string& key) {
    std::string pat="\""+key+"\"";
    size_t p=src.find(pat); if(p==std::string::npos) return "";
    p=src.find('{',p); if(p==std::string::npos) return "";
    int depth=0; for(size_t i=p;i<src.size();i++){ if(src[i]=='{')depth++; else if(src[i]=='}'){depth--; if(depth==0) return src.substr(p,i-p+1);} }
    return "";
}
static std::string jsonGetArr(const std::string& src, const std::string& key) {
    std::string pat="\""+key+"\"";
    size_t p=src.find(pat); if(p==std::string::npos) return "";
    p=src.find('[',p); if(p==std::string::npos) return "";
    int depth=0; for(size_t i=p;i<src.size();i++){ if(src[i]=='[')depth++; else if(src[i]==']'){depth--; if(depth==0) return src.substr(p,i-p+1);} }
    return "";
}
static std::string jsonGetStr(const std::string& src, const std::string& key, const std::string& def="") {
    std::string pat="\""+key+"\"";
    size_t p=src.find(pat); if(p==std::string::npos) return def;
    p=src.find(':',p); if(p==std::string::npos) return def;
    p++; while(p<src.size() && isspace((unsigned char)src[p])) p++;
    if(p<src.size() && src[p]=='"'){ size_t e=src.find('"',p+1); if(e!=std::string::npos) return src.substr(p+1,e-p-1); }
    return def;
}
static long long jsonGetInt(const std::string& src, const std::string& key, long long def=0) {
    std::string pat="\""+key+"\"";
    size_t p=src.find(pat); if(p==std::string::npos) return def;
    p=src.find(':',p); if(p==std::string::npos) return def;
    size_t e=p+1; while(e<src.size() && std::string(" \t\r\n\"").find(src[e])!=std::string::npos) e++;
    size_t s=e; while(e<src.size() && std::string("-+xX0123456789abcdefABCDEF.").find(src[e])!=std::string::npos) e++;
    if(e<=s) return def; return parseNum(src.substr(s,e-s));
}
static bool jsonGetBool(const std::string& src, const std::string& key, bool def=false) {
    std::string pat="\""+key+"\"";
    size_t p=src.find(pat); if(p==std::string::npos) return def;
    p=src.find(':',p); if(p==std::string::npos) return def;
    auto rest = src.substr(p+1, 20);
    if (rest.find("true")!=std::string::npos) return true;
    if (rest.find("false")!=std::string::npos) return false;
    return def;
}
static std::vector<std::string> jsonArrStrings(const std::string& arr) {
    std::vector<std::string> out; if(arr.size()<2) return out;
    std::string inner = arr.substr(1, arr.size()-2);
    std::stringstream ss(inner); std::string item;
    while(std::getline(ss,item,',')) {
        std::string t; for(char c:item) if(c!='"'&&!isspace((unsigned char)c)) t.push_back(c);
        if(!t.empty()) out.push_back(t);
    }
    return out;
}

static void loadConfig(const std::string& path) {
    std::string raw = readFile(path);
    if (raw.empty()) return;
    std::lock_guard<std::mutex> lk(g_mtx);
    g_cfgRaw = raw;
    auto meta = jsonGetObj(raw,"meta");
    if(!meta.empty()){
        std::string pkg=jsonGetStr(meta,"game_package",""); if(!pkg.empty()) g_pkg=pkg;
        std::string lib=jsonGetStr(meta,"target_lib",""); if(!lib.empty()) g_lib=lib;
    }
    auto feats = jsonGetObj(raw,"features");
    if(!feats.empty()){
        for (auto k : {"money","aimbot","esp","speed","god_mode","no_recoil","noclip","fly","highjump","aim"}) {
            // only set if not explicitly set by user already? we load defaults
            bool v=jsonGetBool(feats,k,g_feat.count(k)?g_feat[k]:false);
            if(!g_feat.count("__user_"+std::string(k))) g_feat[k]=v;
        }
    }
    auto limits = jsonGetObj(raw,"limits");
    if(!limits.empty()){
        long long mm = jsonGetInt(limits,"max_money", g_moneyTarget.load());
        if(!g_int.count("__user_money_target")) g_moneyTarget.store(mm);
    }
    LOGI("config loaded pkg=%s lib=%s", g_pkg.c_str(), g_lib.c_str());
}

static uintptr_t resolveChain(pid_t pid, uintptr_t base, const std::vector<uintptr_t>& offsets) {
    if (offsets.empty()) return 0;
    uintptr_t addr = base;
    for (size_t i=0;i<offsets.size();i++) {
        addr += offsets[i];
        if (i+1 < offsets.size()) {
            uintptr_t next=0;
            if (!readVal(pid, addr, next) || next==0) return 0;
            addr = next;
        }
    }
    return addr;
}

static std::vector<uintptr_t> parseOffsets(const std::string& arr) {
    std::vector<uintptr_t> out;
    for (auto& s: jsonArrStrings(arr)) out.push_back((uintptr_t)parseNum(s));
    return out;
}

static void applySimplePatch(const char* featKey, const char* cfgKey, uint32_t type, double onVal, double offVal) {
    bool on = false; { std::lock_guard<std::mutex> lk(g_mtx); on = g_feat[featKey]; }
    auto offArr = jsonGetArr(g_cfgRaw, cfgKey);
    auto offs = parseOffsets(offArr);
    if (offs.empty() || g_pid<=0 || g_base==0) return;
    uintptr_t addr = resolveChain(g_pid, g_base, offs);
    if (!addr) return;
    if (type==1) { int32_t v = (int32_t)(on?onVal:offVal); writeVal(g_pid, addr, v); }
    else if (type==2) { float v = (float)(on?onVal:offVal); writeVal(g_pid, addr, v); }
    else if (type==3) { double v = on?onVal:offVal; writeVal(g_pid, addr, v); }
}

static void applyAllPatches() {
    if (g_pid<=0) return;
    if (g_base==0) g_base = findModuleBase(g_pid, g_lib);

    bool speed=false,god=false,noclip=false,fly=false,aim=false,esp=false,recoil=false;
    { std::lock_guard<std::mutex> lk(g_mtx);
      speed=g_feat["speed"]; god=g_feat["god"]||g_feat["god_mode"]; noclip=g_feat["noclip"]; fly=g_feat["fly"];
      aim=g_feat["aim"]||g_feat["aimbot"]; esp=g_feat["esp"]; recoil=g_feat["no_recoil"]; }

    // Apply configured offset patches from config
    // speed
    {
        auto arr=jsonGetArr(g_cfgRaw,"speed_offsets"); auto offs=parseOffsets(arr);
        if(!offs.empty() && g_base){ uintptr_t a=resolveChain(g_pid,g_base,offs); if(a){ float v=speed? (g_flt.count("speed_val")?g_flt["speed_val"]:8.0f) : 1.0f; writeVal(g_pid,a,v); } }
    }
    // god
    {
        auto arr=jsonGetArr(g_cfgRaw,"god_offsets"); auto offs=parseOffsets(arr);
        if(!offs.empty() && g_base){ uintptr_t a=resolveChain(g_pid,g_base,offs); if(a){ float v=god?999999.f:100.f; writeVal(g_pid,a,v); } }
    }
    // noclip
    {
        auto arr=jsonGetArr(g_cfgRaw,"noclip_offsets"); auto offs=parseOffsets(arr);
        if(!offs.empty() && g_base){ uintptr_t a=resolveChain(g_pid,g_base,offs); if(a){ int32_t v=noclip?0:1; writeVal(g_pid,a,v); } }
    }
    // fly
    {
        auto arr=jsonGetArr(g_cfgRaw,"fly_offsets"); auto offs=parseOffsets(arr);
        if(!offs.empty() && g_base){ uintptr_t a=resolveChain(g_pid,g_base,offs); if(a){ int32_t v=fly?1:0; writeVal(g_pid,a,v); } }
    }
    // recoil
    {
        auto arr=jsonGetArr(g_cfgRaw,"recoil_offsets"); auto offs=parseOffsets(arr);
        if(!offs.empty() && g_base){ uintptr_t a=resolveChain(g_pid,g_base,offs); if(a){ float v=recoil?0.f:1.f; writeVal(g_pid,a,v); } }
    }
    // aim - if offsets configured, write FOV/enable flag
    {
        auto arr=jsonGetArr(g_cfgRaw,"aim_offsets"); auto offs=parseOffsets(arr);
        if(!offs.empty() && g_base){ uintptr_t a=resolveChain(g_pid,g_base,offs); if(a){ int32_t v=aim?1:0; writeVal(g_pid,a,v); } }
    }
    // esp - memory flag if configured
    {
        auto arr=jsonGetArr(g_cfgRaw,"esp_offsets"); auto offs=parseOffsets(arr);
        if(!offs.empty() && g_base){ uintptr_t a=resolveChain(g_pid,g_base,offs); if(a){ int32_t v=esp?1:0; writeVal(g_pid,a,v); } }
    }
}

static void workerLoop() {
    LOGI("worker start");
    while (g_running.load()) {
        pid_t pid = findPid(g_pkg);
        if (pid <= 0) {
            std::lock_guard<std::mutex> lk(g_mtx);
            g_status = "waiting for " + g_pkg;
            g_pid = -1; g_base = 0;
            std::this_thread::sleep_for(std::chrono::milliseconds(1500));
            continue;
        }
        {
            std::lock_guard<std::mutex> lk(g_mtx);
            g_pid = pid;
            if (g_base==0) g_base = findModuleBase(pid, g_lib);
            g_status = "attached pid=" + std::to_string(pid) + " base=" + std::to_string((unsigned long long)g_base);
        }

        bool moneyOn=false;
        { std::lock_guard<std::mutex> lk(g_mtx); moneyOn = g_feat["money"]; }

        if (moneyOn) {
            g_moneyFreeze.store(true);
            freezeMoney();
        } else {
            if (g_moneyFreeze.exchange(false)) restoreMoney();
        }

        applyAllPatches();

        std::this_thread::sleep_for(std::chrono::milliseconds(moneyOn ? 80 : 400));
    }
    if (g_moneyFreeze.exchange(false)) restoreMoney();
    std::lock_guard<std::mutex> lk(g_mtx);
    g_status = "stopped";
    LOGI("worker stop");
}

static std::string jstr(JNIEnv* env, jstring s) {
    if(!s) return "";
    const char* c = env->GetStringUTFChars(s,nullptr);
    std::string out = c?c:"";
    env->ReleaseStringUTFChars(s,c);
    return out;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_zeronex_riorise_NativeBridge_init(JNIEnv* env, jclass, jstring pkg, jstring cfg) {
    std::string p = jstr(env,pkg);
    std::string c = jstr(env,cfg);
    { std::lock_guard<std::mutex> lk(g_mtx); if(!p.empty()) g_pkg=p; g_cfgPath=c; g_status="init"; }
    if(!c.empty()) loadConfig(c);
    LOGI("init pkg=%s cfg=%s", g_pkg.c_str(), g_cfgPath.c_str());
    return JNI_TRUE;
}

extern "C" JNIEXPORT void JNICALL
Java_com_zeronex_riorise_NativeBridge_start(JNIEnv*, jclass) {
    if (g_running.exchange(true)) return;
    g_thread = std::thread(workerLoop);
}

extern "C" JNIEXPORT void JNICALL
Java_com_zeronex_riorise_NativeBridge_stop(JNIEnv*, jclass) {
    g_running.store(false);
    if (g_thread.joinable()) g_thread.join();
}

extern "C" JNIEXPORT void JNICALL
Java_com_zeronex_riorise_NativeBridge_setFeature(JNIEnv* env, jclass, jstring key, jboolean enabled) {
    std::string k = jstr(env,key);
    bool v = enabled==JNI_TRUE;
    { std::lock_guard<std::mutex> lk(g_mtx); g_feat[k]=v; g_feat["__user_"+k]=true; }
    LOGI("feature %s=%d", k.c_str(), v?1:0);
    if (k=="money" && !v) { g_moneyFreeze.store(false); restoreMoney(); }
    if (k=="money" && v) { g_moneyLastScan = 0; }
}

extern "C" JNIEXPORT void JNICALL
Java_com_zeronex_riorise_NativeBridge_setInt(JNIEnv* env, jclass, jstring key, jint value) {
    std::string k=jstr(env,key); int v=(int)value;
    std::lock_guard<std::mutex> lk(g_mtx); g_int[k]=v;
    if (k=="money_target" || k=="money") { g_moneyTarget.store((long long)v); g_int["__user_money_target"]=1; }
}

extern "C" JNIEXPORT void JNICALL
Java_com_zeronex_riorise_NativeBridge_setFloat(JNIEnv* env, jclass, jstring key, jfloat value) {
    std::string k=jstr(env,key); float v=(float)value;
    std::lock_guard<std::mutex> lk(g_mtx); g_flt[k]=v;
}

extern "C" JNIEXPORT void JNICALL
Java_com_zeronex_riorise_NativeBridge_setMoneyValue(JNIEnv*, jclass, jlong value) {
    g_moneyTarget.store((long long)value);
    { std::lock_guard<std::mutex> lk(g_mtx); g_int["__user_money_target"]=1; }
    long long t = nowMs();
    if (t - g_moneyLastScan > 800) { g_moneyLastScan=t; std::thread([v=(long long)value]{ scanMoneyValue(v); }).detach(); }
    LOGI("money target=%lld", (long long)value);
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_zeronex_riorise_NativeBridge_getStatus(JNIEnv* env, jclass) {
    std::lock_guard<std::mutex> lk(g_mtx);
    std::string s = g_status;
    s += " | moneyHits=" + std::to_string(g_moneyHits.size());
    s += " type=" + std::to_string(g_moneyType);
    s += " target=" + std::to_string(g_moneyTarget.load());
    return env->NewStringUTF(s.c_str());
}

extern "C" JNIEXPORT void JNICALL
Java_com_zeronex_riorise_NativeBridge_reloadConfig(JNIEnv* env, jclass, jstring cfg) {
    std::string c=jstr(env,cfg);
    { std::lock_guard<std::mutex> lk(g_mtx); g_cfgPath=c; }
    if(!c.empty()) loadConfig(c);
}
