#include <jni.h>

#include <android/api-level.h>
#include <android/log.h>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <initializer_list>
#include <memory>
#include <pthread.h>
#include <string>
#include <sys/prctl.h>
#include <unistd.h>
#include <vector>

#ifdef FP_ENGINE_LOG
#include <android/set_abort_message.h>
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <thread>
#endif

#include "../funeos/player/core/log.h"
#include "core.h"
#include "crashrec.h"
#include "saf_source.h"
#include "saf_treefs.h"
#include "wire.h"

namespace {

static_assert(int(fp::SafErr::Ok) == 0 && int(fp::SafErr::Gone) == 1 && int(fp::SafErr::Revoked) == 2 &&
                  int(fp::SafErr::Unmounted) == 3 && int(fp::SafErr::Io) == 4 && int(fp::SafErr::Timeout) == 5,
              "the SafErr order of SafTree.kt");
static_assert(int(fp::RootAccess::Write) == 0 && int(fp::RootAccess::ReadOnly) == 1 &&
                  int(fp::RootAccess::NoGrant) == 2,
              "the SafAccess order of SafTree.kt");
static_assert(int(fp::w::DelAnswer::Done) == 0 && int(fp::w::DelAnswer::Partly) == 1 &&
                  int(fp::w::DelAnswer::Refused) == 2 && int(fp::w::DelAnswer::ReadOnly) == 3 &&
                  int(fp::w::DelAnswer::Cue) == 4 && int(fp::w::DelAnswer::NoCard) == 5 &&
                  int(fp::w::DelAnswer::NoWrite) == 6 && int(fp::w::DelAnswer::Running) == 7,
              "the DelAnswer order of Call.kt");
static_assert(int(fp::w::Renamed::Done) == 0 && int(fp::w::Renamed::NameTaken) == 1 &&
                  int(fp::w::Renamed::NameNotAllowed) == 2 && int(fp::w::Renamed::Gone) == 3,
              "the Renamed order of the kit's Playlists.kt");

constexpr int32_t kRootAdded = 0;
constexpr int32_t kRootUnwritten = 1;

pthread_key_t g_attached;

void detach(void* vm)
{
    static_cast<JavaVM*>(vm)->DetachCurrentThread();
}

JNIEnv* env_of(JavaVM* vm)
{
    JNIEnv* env = nullptr;
    if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_OK)
        return env;
    if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK)
        return nullptr;
    pthread_setspecific(g_attached, vm);
    return env;
}

int64_t boot_ns()
{
    timespec ts;
    clock_gettime(CLOCK_BOOTTIME, &ts);
    return int64_t(ts.tv_sec) * 1000000000 + ts.tv_nsec;
}

std::string boot_id()
{
    char b[64] = {};
    FILE* f = fopen("/proc/sys/kernel/random/boot_id", "re");
    if (!f)
        return {};
    bool read = fgets(b, sizeof b, f) != nullptr;
    fclose(f);
    if (!read)
        return {};
    std::string id{b};
    while (!id.empty() && (id.back() == '\n' || id.back() == ' '))
        id.pop_back();
    if (id.empty() || id == "-" || id.find_first_not_of("0123456789abcdef-") != std::string::npos)
        return {};
    return id;
}

std::vector<uint8_t> bytes_in(JNIEnv* env, jbyteArray a)
{
    std::vector<uint8_t> b;
    if (!a)
        return b;
    b.resize(size_t(env->GetArrayLength(a)));
    if (!b.empty())
        env->GetByteArrayRegion(a, 0, jsize(b.size()), reinterpret_cast<jbyte*>(b.data()));
    return b;
}

jbyteArray bytes_of(JNIEnv* env, const std::vector<uint8_t>& b)
{
    jbyteArray a = env->NewByteArray(jsize(b.size()));
    if (a && !b.empty())
        env->SetByteArrayRegion(a, 0, jsize(b.size()), reinterpret_cast<const jbyte*>(b.data()));
    return a;
}

std::string text_in(JNIEnv* env, jstring s)
{
    const char* c = env->GetStringUTFChars(s, nullptr);
    std::string out = c ? c : "";
    if (c)
        env->ReleaseStringUTFChars(s, c);
    return out;
}

fp::SafErr saf_err(int32_t v)
{
    return v >= 0 && v <= int32_t(fp::SafErr::Taken) ? fp::SafErr(v) : fp::SafErr::Io;
}

class Upcalls {
public:
    Upcalls(JavaVM* vm, jobject host) : vm_(vm), host_(host) {}
    bool bind(JNIEnv* env)
    {
        jclass c = env->GetObjectClass(host_);
        auto get = [env, c](jmethodID& m, const char* name, const char* sig) {
            m = env->GetMethodID(c, name, sig);
            if (m)
                return true;
            env->ExceptionClear();
            return false;
        };
        bool ok = get(route_, "route", "(IIII)[B") && get(clear_route_, "clearRoute", "()V") &&
                  get(roots_, "roots", "(Z)[B") && get(add_, "add", "(Ljava/lang/String;)[B") &&
                  get(remove_, "remove", "(Ljava/lang/String;)Z") &&
                  get(saf_roots_, "safRoots", "()[I") && get(saf_state_, "safState", "(IZ)[B") &&
                  get(saf_doc_, "safDoc", "(ILjava/lang/String;)[B") &&
                  get(saf_children_, "safChildren", "(ILjava/lang/String;)[B") &&
                  get(saf_open_, "safOpen", "(ILjava/lang/String;)I") && get(saf_access_, "safAccess", "(I)I") &&
                  get(saf_delete_, "safDelete", "(ILjava/lang/String;)I") && get(saf_release_, "safRelease", "()V") &&
                  get(saf_create_, "safCreate", "(ILjava/lang/String;Ljava/lang/String;Z)[B") &&
                  get(saf_write_, "safWrite", "(ILjava/lang/String;)I") &&
                  get(saf_rename_, "safRename", "(ILjava/lang/String;Ljava/lang/String;)[B") &&
                  get(scale_, "scale", "(IJJI)[B") &&
                  get(photo_card_, "photoCard", "(IJJIIIIZ)[B") &&
                  get(photo_fetched_, "photoFetched", "(Ljava/lang/String;II)[B") &&
                  get(usb_probe_, "usbProbe", "(Ljava/lang/String;)[B") &&
                  get(usb_hold_, "usbHold", "(Ljava/lang/String;[Ljava/lang/String;)[B") &&
                  get(usb_release_, "usbRelease", "(Ljava/lang/String;)I") &&
                  get(usb_closed_, "usbClosed", "(Ljava/lang/String;)V") &&
                  get(usb_leaked_, "usbLeaked", "(Ljava/lang/String;)V") &&
                  get(usb_reattach_, "usbReattach", "()[B") &&
                  get(stream_at_most_, "streamAtMost", "(II)V") && get(stream_set_, "streamSet", "(I)V") &&
                  get(route_track_, "routeTrack", "(Landroid/media/AudioRouting;I)I") &&
                  get(arm_track_, "armTrack", "(Landroid/media/AudioRouting;JI)I") &&
                  get(disarm_track_, "disarmTrack", "(Landroid/media/AudioRouting;J)V");
        env->DeleteLocalRef(c);
        return ok;
    }

    void set_check(std::function<void()> f) { check_ = std::move(f); }

    void route(const fp::RouteReq& r, fp::w::RouteAnswer& out)
    {
        out = fp::w::RouteAnswer{};
        JNIEnv* env = enter();
        if (!env)
            return;
        auto a = static_cast<jbyteArray>(env->CallObjectMethod(host_, route_, jint(r.route), jint(r.fmt.rate),
                                                               jint(r.fmt.bits), jint(r.fmt.channels)));
        if (cleared(env) || !a)
            return;
        std::vector<uint8_t> b = bytes_in(env, a);
        env->DeleteLocalRef(a);
        if (!fp::w::decode(b.data(), b.size(), out))
            out = fp::w::RouteAnswer{};
    }

    void clear_route()
    {
        JNIEnv* env = enter();
        if (!env)
            return;
        env->CallVoidMethod(host_, clear_route_);
        cleared(env);
    }

    std::vector<uint8_t> roots(bool fresh)
    {
        JNIEnv* env = enter();
        if (!env)
            return {};
        auto a = static_cast<jbyteArray>(env->CallObjectMethod(host_, roots_, jboolean(fresh)));
        if (cleared(env))
            return {};
        std::vector<uint8_t> b = bytes_in(env, a);
        env->DeleteLocalRef(a);
        return b;
    }

    fp::RootAdd add(const std::string& uri, std::string& err)
    {
        JNIEnv* env = enter();
        if (!env)
            return fp::RootAdd::Rejected;
        jstring s = env->NewStringUTF(uri.c_str());
        if (!s) {
            env->ExceptionClear();
            err = "root uri";
            return fp::RootAdd::Rejected;
        }
        auto a = static_cast<jbyteArray>(env->CallObjectMethod(host_, add_, s));
        env->DeleteLocalRef(s);
        jthrowable t = env->ExceptionOccurred();
        if (t) {
            env->ExceptionClear();
            err = message(env, t);
            env->DeleteLocalRef(t);
            return fp::RootAdd::Rejected;
        }
        std::vector<uint8_t> b = bytes_in(env, a);
        env->DeleteLocalRef(a);
        fp::w::Reader in(b.data(), b.size());
        int32_t answer = in.i32();
        std::string line = in.str();
        if (!in.done() || (answer != kRootAdded && answer != kRootUnwritten)) {
            err = "root answer";
            return fp::RootAdd::Rejected;
        }
        if (answer == kRootAdded)
            return fp::RootAdd::Added;
        err = line;
        return fp::RootAdd::Unwritten;
    }

    bool remove(const std::string& uri)
    {
        JNIEnv* env = enter();
        if (!env)
            return false;
        jstring s = env->NewStringUTF(uri.c_str());
        if (!s) {
            env->ExceptionClear();
            return false;
        }
        jboolean ok = env->CallBooleanMethod(host_, remove_, s);
        env->DeleteLocalRef(s);
        return !cleared(env) && ok == JNI_TRUE;
    }

    void saf_roots(std::vector<uint32_t>& out)
    {
        out.clear();
        JNIEnv* env = enter();
        if (!env)
            return;
        auto a = static_cast<jintArray>(env->CallObjectMethod(host_, saf_roots_));
        if (cleared(env) || !a)
            return;
        std::vector<jint> v(size_t(env->GetArrayLength(a)));
        if (!v.empty())
            env->GetIntArrayRegion(a, 0, jsize(v.size()), v.data());
        env->DeleteLocalRef(a);
        for (jint n : v)
            out.push_back(uint32_t(n));
    }

    std::vector<uint8_t> saf_state(uint32_t root, bool fresh)
    {
        JNIEnv* env = enter();
        if (!env)
            return {};
        auto a = static_cast<jbyteArray>(env->CallObjectMethod(host_, saf_state_, jint(root), jboolean(fresh)));
        if (cleared(env))
            return {};
        std::vector<uint8_t> b = bytes_in(env, a);
        env->DeleteLocalRef(a);
        return b;
    }

    std::vector<uint8_t> saf_docs(bool children, uint32_t root, const std::string& id)
    {
        JNIEnv* env = enter();
        if (!env)
            return {};
        jstring s = env->NewStringUTF(id.c_str());
        if (!s) {
            env->ExceptionClear();
            return {};
        }
        auto a = static_cast<jbyteArray>(env->CallObjectMethod(host_, children ? saf_children_ : saf_doc_, jint(root), s));
        env->DeleteLocalRef(s);
        if (cleared(env))
            return {};
        std::vector<uint8_t> b = bytes_in(env, a);
        env->DeleteLocalRef(a);
        return b;
    }

    int saf_open(uint32_t root, const std::string& id)
    {
        JNIEnv* env = enter();
        if (!env)
            return -1 - int(fp::SafErr::Io);
        jstring s = env->NewStringUTF(id.c_str());
        if (!s) {
            env->ExceptionClear();
            return -1 - int(fp::SafErr::Io);
        }
        jint r = env->CallIntMethod(host_, saf_open_, jint(root), s);
        env->DeleteLocalRef(s);
        return cleared(env) ? -1 - int(fp::SafErr::Io) : r;
    }

    fp::RootAccess saf_access(uint32_t root)
    {
        JNIEnv* env = enter();
        if (!env)
            return fp::RootAccess::NoGrant;
        jint r = env->CallIntMethod(host_, saf_access_, jint(root));
        if (cleared(env) || r < 0 || r > int32_t(fp::RootAccess::NoGrant))
            return fp::RootAccess::NoGrant;
        return fp::RootAccess(r);
    }

    fp::SafErr saf_delete(uint32_t root, const std::string& id)
    {
        JNIEnv* env = enter();
        if (!env)
            return fp::SafErr::Io;
        jstring s = env->NewStringUTF(id.c_str());
        if (!s) {
            env->ExceptionClear();
            return fp::SafErr::Io;
        }
        jint r = env->CallIntMethod(host_, saf_delete_, jint(root), s);
        env->DeleteLocalRef(s);
        return cleared(env) ? fp::SafErr::Io : saf_err(r);
    }

    fp::SafErr saf_made(bool rename, uint32_t root, const std::string& id, const std::string& name, bool dir,
                        std::string& out)
    {
        out.clear();
        JNIEnv* env = enter();
        if (!env)
            return fp::SafErr::Io;
        jstring s = env->NewStringUTF(id.c_str());
        jstring n = s ? env->NewStringUTF(name.c_str()) : nullptr;
        if (!s || !n) {
            env->ExceptionClear();
            if (s)
                env->DeleteLocalRef(s);
            return fp::SafErr::Io;
        }
        auto a = static_cast<jbyteArray>(rename ? env->CallObjectMethod(host_, saf_rename_, jint(root), s, n)
                                                : env->CallObjectMethod(host_, saf_create_, jint(root), s, n,
                                                                        jboolean(dir)));
        env->DeleteLocalRef(n);
        env->DeleteLocalRef(s);
        if (cleared(env))
            return fp::SafErr::Io;
        std::vector<uint8_t> b = bytes_in(env, a);
        env->DeleteLocalRef(a);
        fp::w::Reader in(b.data(), b.size());
        fp::SafErr e = saf_err(in.i32());
        out = in.str();
        return in.ok() ? e : fp::SafErr::Io;
    }

    int saf_write(uint32_t root, const std::string& id)
    {
        JNIEnv* env = enter();
        if (!env)
            return -1 - int(fp::SafErr::Io);
        jstring s = env->NewStringUTF(id.c_str());
        if (!s) {
            env->ExceptionClear();
            return -1 - int(fp::SafErr::Io);
        }
        jint r = env->CallIntMethod(host_, saf_write_, jint(root), s);
        env->DeleteLocalRef(s);
        return cleared(env) ? -1 - int(fp::SafErr::Io) : r;
    }

    void saf_release()
    {
        JNIEnv* env = enter();
        if (!env)
            return;
        env->CallVoidMethod(host_, saf_release_);
        cleared(env);
    }

    fp::Scaled scale(int fd, int64_t offset, int64_t length, int side, std::vector<uint8_t>& out)
    {
        out.clear();
        JNIEnv* env = enter();
        if (!env)
            return fp::Scaled::Failed;
        auto a = static_cast<jbyteArray>(
            env->CallObjectMethod(host_, scale_, jint(fd), jlong(offset), jlong(length), jint(side)));
        if (cleared(env))
            return fp::Scaled::Failed;
        if (!a)
            return fp::Scaled::Fits;
        out = bytes_in(env, a);
        env->DeleteLocalRef(a);
        return out.empty() ? fp::Scaled::Undecodable : fp::Scaled::Copy;
    }

    fp::PhotoRes photo_card(int fd, int64_t size, uint32_t crc, uint16_t fx, uint16_t fy, int w, int h, bool whole,
                            std::vector<uint8_t>& out)
    {
        out.clear();
        JNIEnv* env = enter();
        if (!env)
            return fp::PhotoRes::Error;
        auto a = static_cast<jbyteArray>(env->CallObjectMethod(host_, photo_card_, jint(fd), jlong(size), jlong(crc),
                                                               jint(fx), jint(fy), jint(w), jint(h),
                                                               jboolean(whole ? JNI_TRUE : JNI_FALSE)));
        if (cleared(env) || !a)
            return fp::PhotoRes::Error;
        std::vector<uint8_t> b = bytes_in(env, a);
        env->DeleteLocalRef(a);
        fp::w::Reader in(b.data(), b.size());
        int32_t res = in.i32();
        if (!in.ok() || res < 0 || res > int32_t(fp::PhotoRes::Error))
            return fp::PhotoRes::Error;
        out.assign(b.begin() + 4, b.end());
        return fp::PhotoRes(res);
    }

    fp::PhotoRes photo_fetched(const std::string& id, int w, int h, std::vector<uint8_t>& out)
    {
        out.clear();
        JNIEnv* env = enter();
        if (!env)
            return fp::PhotoRes::Error;
        jstring s = env->NewStringUTF(id.c_str());
        if (!s) {
            env->ExceptionClear();
            return fp::PhotoRes::Error;
        }
        auto a = static_cast<jbyteArray>(env->CallObjectMethod(host_, photo_fetched_, s, jint(w), jint(h)));
        env->DeleteLocalRef(s);
        if (cleared(env) || !a)
            return fp::PhotoRes::Error;
        std::vector<uint8_t> b = bytes_in(env, a);
        env->DeleteLocalRef(a);
        fp::w::Reader in(b.data(), b.size());
        int32_t res = in.i32();
        if (!in.ok() || res < 0 || res > int32_t(fp::PhotoRes::None))
            return fp::PhotoRes::Error;
        out.assign(b.begin() + 4, b.end());
        return fp::PhotoRes(res);
    }

    std::vector<uint8_t> usb_answer(bool hold, const std::string& use, const std::vector<std::string>& refused = {})
    {
        JNIEnv* env = enter();
        if (!env)
            return {};
        jstring u = env->NewStringUTF(use.c_str());
        if (!u) {
            env->ExceptionClear();
            return {};
        }
        jbyteArray a = nullptr;
        if (hold) {
            jclass sc = env->FindClass("java/lang/String");
            jobjectArray names = sc ? env->NewObjectArray(jsize(refused.size()), sc, nullptr) : nullptr;
            if (sc)
                env->DeleteLocalRef(sc);
            if (!names) {
                env->ExceptionClear();
                env->DeleteLocalRef(u);
                return {};
            }
            for (size_t i = 0; i < refused.size(); i++) {
                jstring s = env->NewStringUTF(refused[i].c_str());
                if (!s) {
                    env->ExceptionClear();
                    continue;
                }
                env->SetObjectArrayElement(names, jsize(i), s);
                env->DeleteLocalRef(s);
            }
            a = static_cast<jbyteArray>(env->CallObjectMethod(host_, usb_hold_, u, names));
            env->DeleteLocalRef(names);
        } else {
            a = static_cast<jbyteArray>(env->CallObjectMethod(host_, usb_probe_, u));
        }
        env->DeleteLocalRef(u);
        if (cleared(env) || !a)
            return {};
        std::vector<uint8_t> b = bytes_in(env, a);
        env->DeleteLocalRef(a);
        return b;
    }

    void usb_leaked(const std::string& name)
    {
        JNIEnv* env = enter();
        if (!env)
            return;
        jstring s = env->NewStringUTF(name.c_str());
        if (!s) {
            env->ExceptionClear();
            return;
        }
        env->CallVoidMethod(host_, usb_leaked_, s);
        env->DeleteLocalRef(s);
        cleared(env);
    }

    int32_t usb_name(bool closed, const std::string& name)
    {
        JNIEnv* env = enter();
        if (!env)
            return -1;
        jstring s = env->NewStringUTF(name.c_str());
        if (!s) {
            env->ExceptionClear();
            return -1;
        }
        jint out = -1;
        if (closed)
            env->CallVoidMethod(host_, usb_closed_, s);
        else
            out = env->CallIntMethod(host_, usb_release_, s);
        env->DeleteLocalRef(s);
        return cleared(env) ? -1 : out;
    }

    void stream_at_most(int pct, int32_t opened)
    {
        JNIEnv* env = enter();
        if (!env)
            return;
        env->CallVoidMethod(host_, stream_at_most_, jint(pct), jint(opened));
        cleared(env);
    }

    void stream_set(int pct)
    {
        JNIEnv* env = enter();
        if (!env)
            return;
        env->CallVoidMethod(host_, stream_set_, jint(pct));
        cleared(env);
    }

    int32_t route_track(void* routing, int32_t device)
    {
        JNIEnv* env = enter();
        if (!env)
            return fp::kTrackRefused;
        jint id = env->CallIntMethod(host_, route_track_, static_cast<jobject>(routing), jint(device));
        return cleared(env) ? fp::kTrackRefused : int32_t(id);
    }

    int32_t arm_track(void* routing, int64_t handle, int32_t gen)
    {
        JNIEnv* env = enter();
        if (!env)
            return fp::kTrackRefused;
        jint id = env->CallIntMethod(host_, arm_track_, static_cast<jobject>(routing), jlong(handle), jint(gen));
        return cleared(env) ? fp::kTrackRefused : int32_t(id);
    }

    void disarm_track(void* routing, int64_t handle)
    {
        JNIEnv* env = enter();
        if (!env)
            return;
        env->CallVoidMethod(host_, disarm_track_, static_cast<jobject>(routing), jlong(handle));
        cleared(env);
    }

    std::string usb_reattach(int32_t& id)
    {
        id = -1;
        JNIEnv* env = enter();
        if (!env)
            return {};
        auto a = static_cast<jbyteArray>(env->CallObjectMethod(host_, usb_reattach_));
        if (cleared(env) || !a)
            return {};
        std::vector<uint8_t> b = bytes_in(env, a);
        env->DeleteLocalRef(a);
        fp::w::Reader in(b.data(), b.size());
        std::string name = in.str();
        int32_t out = in.i32();
        if (!in.done())
            return {};
        id = out;
        return name;
    }

private:
    JNIEnv* enter()
    {
        if (check_)
            check_();
        return env_of(vm_);
    }

    static bool cleared(JNIEnv* env)
    {
        if (!env->ExceptionCheck())
            return false;
        env->ExceptionClear();
        return true;
    }

    static std::string message(JNIEnv* env, jthrowable t)
    {
        jclass c = env->FindClass("java/lang/Throwable");
        jmethodID m = c ? env->GetMethodID(c, "getMessage", "()Ljava/lang/String;") : nullptr;
        auto s = m ? static_cast<jstring>(env->CallObjectMethod(t, m)) : nullptr;
        if (env->ExceptionCheck())
            env->ExceptionClear();
        std::string out = s ? text_in(env, s) : std::string("root refused");
        if (s)
            env->DeleteLocalRef(s);
        if (c)
            env->DeleteLocalRef(c);
        return out;
    }

    JavaVM* vm_;
    jobject host_;
    jmethodID route_ = nullptr, clear_route_ = nullptr, roots_ = nullptr, add_ = nullptr, remove_ = nullptr;
    jmethodID saf_roots_ = nullptr;
    jmethodID saf_state_ = nullptr, saf_doc_ = nullptr, saf_children_ = nullptr, saf_open_ = nullptr;
    jmethodID saf_access_ = nullptr, saf_delete_ = nullptr, saf_release_ = nullptr;
    jmethodID saf_create_ = nullptr, saf_write_ = nullptr, saf_rename_ = nullptr;
    jmethodID scale_ = nullptr, photo_card_ = nullptr, photo_fetched_ = nullptr;
    jmethodID usb_probe_ = nullptr, usb_hold_ = nullptr, usb_release_ = nullptr, usb_closed_ = nullptr;
    jmethodID usb_reattach_ = nullptr, usb_leaked_ = nullptr;
    jmethodID stream_at_most_ = nullptr, stream_set_ = nullptr;
    jmethodID route_track_ = nullptr, arm_track_ = nullptr, disarm_track_ = nullptr;
    std::function<void()> check_;
};

class JniRoots : public fp::RootTable {
public:
    explicit JniRoots(Upcalls& up) : up_(up) {}

    std::vector<fp::w::Root> list(bool fresh = false) const override
    {
        std::vector<uint8_t> b = up_.roots(fresh);
        fp::w::Reader in(b.data(), b.size());
        std::vector<fp::w::Root> out;
        int32_t n = in.i32();
        for (int32_t i = 0; i < n && in.ok(); i++) {
            fp::w::Root r;
            r.id = in.i32();
            r.uri = in.str();
            r.available = in.flag();
            if (in.ok())
                out.push_back(std::move(r));
        }
        return out;
    }
    fp::RootAdd add(const std::string& uri, std::string& err) override { return up_.add(uri, err); }
    bool remove(const std::string& uri) override { return up_.remove(uri); }

private:
    Upcalls& up_;
};

class JniLister : public fp::SafLister {
public:
    explicit JniLister(Upcalls& up) : up_(up) {}

    void roots(std::vector<uint32_t>& out) const override { up_.saf_roots(out); }

    fp::SafErr state(uint32_t root, bool fresh, std::string& tree) const override
    {
        std::vector<uint8_t> b = up_.saf_state(root, fresh);
        fp::w::Reader in(b.data(), b.size());
        fp::SafErr e = saf_err(in.i32());
        tree = in.str();
        return in.ok() ? e : fp::SafErr::Io;
    }

    fp::SafErr doc(uint32_t root, const std::string& id, fp::SafDoc& out) const override
    {
        std::vector<fp::SafDoc> docs;
        fp::SafErr e = docs_of(up_.saf_docs(false, root, id), docs);
        if (e == fp::SafErr::Ok && !docs.empty())
            out = docs[0];
        return e;
    }

    fp::SafErr children(uint32_t root, const std::string& id, std::vector<fp::SafDoc>& out) const override
    {
        return docs_of(up_.saf_docs(true, root, id), out);
    }

    fp::SafErr open(uint32_t root, const std::string& id, int& fd) const override
    {
        int r = up_.saf_open(root, id);
        fd = r >= 0 ? r : -1;
        if (r >= 0)
            return fp::SafErr::Ok;
        fp::SafErr e = saf_err(-1 - r);
        return e == fp::SafErr::Ok ? fp::SafErr::Io : e;
    }

    fp::RootAccess access(uint32_t root) const override { return up_.saf_access(root); }

    fp::SafErr remove(uint32_t root, const std::string& id) const override { return up_.saf_delete(root, id); }

    fp::SafErr create(uint32_t root, const std::string& parent, const std::string& name, bool dir,
                      std::string& id) const override
    {
        return up_.saf_made(false, root, parent, name, dir, id);
    }

    fp::SafErr open_write(uint32_t root, const std::string& id, int& fd) const override
    {
        int r = up_.saf_write(root, id);
        fd = r >= 0 ? r : -1;
        if (r >= 0)
            return fp::SafErr::Ok;
        fp::SafErr e = saf_err(-1 - r);
        return e == fp::SafErr::Ok ? fp::SafErr::Io : e;
    }

    fp::SafErr rename(uint32_t root, const std::string& id, const std::string& name, std::string& out) const override
    {
        return up_.saf_made(true, root, id, name, false, out);
    }

    void release() const override { up_.saf_release(); }

private:
    static fp::SafErr docs_of(const std::vector<uint8_t>& b, std::vector<fp::SafDoc>& out)
    {
        out.clear();
        fp::w::Reader in(b.data(), b.size());
        fp::SafErr e = saf_err(in.i32());
        int32_t n = in.i32();
        for (int32_t i = 0; i < n && in.ok(); i++) {
            fp::SafDoc d;
            d.id = in.str();
            d.name = in.str();
            d.mime = in.str();
            d.size = in.i64();
            d.modified_ms = in.i64();
            d.flags = in.i32();
            if (in.ok())
                out.push_back(std::move(d));
        }
        if (!in.ok()) {
            out.clear();
            return fp::SafErr::Io;
        }
        return e;
    }

    Upcalls& up_;
};

class JniDac : public fp::DacHost {
public:
    explicit JniDac(Upcalls& up) : up_(up) {}

    void probe(const std::string& name, fp::DacProbe& out) override
    {
        if (!fp::decode_probe(up_.usb_answer(false, name), out))
            out = fp::DacProbe{fp::kDacError};
    }
    void hold(const std::string& name, fp::DacGrant& out, const std::vector<std::string>& refused) override
    {
        if (fp::decode_grant(up_.usb_answer(true, name, refused), out))
            return;
        if (!out.name.empty() && out.why.empty())
            up_.usb_name(true, out.name);
        out = fp::DacGrant{fp::kDacError};
    }
    int32_t release(const std::string& name) override { return up_.usb_name(false, name); }
    void closed(const std::string& name) override { up_.usb_name(true, name); }
    void leaked(const std::string& name) override { up_.usb_leaked(name); }
    std::string reattach(int32_t& out) override { return up_.usb_reattach(out); }

private:
    Upcalls& up_;
};

class Bound : public fp::CoreHost {
public:
    Bound(JavaVM* vm, jobject host, const std::string& tree)
        : up(vm, host), roots(up), lister(up), dac(up), fs(tree, lister, []() { return boot_ns() / 1000000; })
    {
    }

    void route(const fp::RouteReq& r, fp::w::RouteAnswer& a) override { up.route(r, a); }
    void clear_route() override { up.clear_route(); }

    int open(const std::string& path) override
    {
        int fd = -1;
        fd::TreeRes res = fs.open(path, fd);
        if (res.cls == fd::TreeErr::Ok)
            return fd;
        if (fd >= 0)
            ::close(fd);
        return -1;
    }

    fp::Scaled scale(int fd, int64_t offset, int64_t length, int side, std::vector<uint8_t>& out) override
    {
        return up.scale(fd, offset, length, side, out);
    }

    void stream_at_most(int pct, int32_t opened) override { up.stream_at_most(pct, opened); }
    void stream_set(int pct) override { up.stream_set(pct); }

    Upcalls up;
    JniRoots roots;
    JniLister lister;
    JniDac dac;
    fp::SafTreeFs fs;
    std::unique_ptr<fp::Core> core;
};

Bound* bound(jlong handle)
{
    return reinterpret_cast<Bound*>(handle);
}

void fail(JNIEnv* env, const char* why)
{
    jclass c = env->FindClass("java/lang/IllegalArgumentException");
    if (c)
        env->ThrowNew(c, why);
}

jlong core_open(JNIEnv* env, jclass, jstring files, jstring cache, jstring tree, jlong lease_ms, jobject host,
                jint offers)
{
    JavaVM* vm = nullptr;
    if (env->GetJavaVM(&vm) != JNI_OK)
        return 0;
    std::string root = text_in(env, tree);
    jobject ref = env->NewGlobalRef(host);
    auto* b = new Bound(vm, ref, root);
    auto drop = [env, b, ref](bool saf) {
        b->core.reset();
        if (saf)
            fp::unregister_saf();
        delete b;
        env->DeleteGlobalRef(ref);
        return jlong(0);
    };
    if (!b->up.bind(env))
        return drop(false);
#ifdef FP_CHECK_UPCALLS
    b->up.set_check([b]() {
        char name[16] = {};
        prctl(PR_GET_NAME, name);
        bool usb = !strcmp(name, "fp-usb");
        if (usb || (b->core && b->core->on_output_thread())) {
            fd::log_info("funeplayer: upcall on %s\n", usb ? "fp-usb" : "fd-output");
#ifdef FP_ENGINE_LOG
            android_set_abort_message(usb ? "funeplayer: upcall on fp-usb" : "funeplayer: upcall on fd-output");
#endif
            abort();
        }
    });
#endif
    fp::CoreConfig c;
    c.files = text_in(env, files);
    c.cache = text_in(env, cache);
    c.tree = root;
    c.boot = boot_id();
    c.fs = &b->fs;
    c.remover = &b->fs;
    c.card = &b->fs;
    c.roots = &b->roots;
    c.lease_ms = lease_ms;
    c.offers = uint8_t(offers);
    bool sles = android_get_device_api_level() < __ANDROID_API_O_MR1__;
    fd::log_info("funeplayer: output stream %s\n", sles ? "opensl" : "aaudio");
    if (sles) {
        fp::SlesHost h;
        h.attach = [vm]() -> void* { return env_of(vm); };
        h.route = [b](void* routing, int32_t device) { return b->up.route_track(routing, device); };
        h.arm = [b](void* routing, int64_t handle, int32_t gen) { return b->up.arm_track(routing, handle, gen); };
        h.disarm = [b](void* routing, int64_t handle) { b->up.disarm_track(routing, handle); };
        c.stream = [h]() { return fp::make_opensl_stream(h); };
    } else {
        c.stream = []() { return fp::make_aaudio_stream(); };
    }
    c.clock = boot_ns;
    c.host = b;
    c.drop_root = [b](uint32_t root) { b->fs.drop_root(root); };
    c.photo_card = [b](int fd, int64_t size, uint32_t crc, uint16_t fx, uint16_t fy, int w, int h, bool whole,
                       std::vector<uint8_t>& out) { return b->up.photo_card(fd, size, crc, fx, fy, w, h, whole, out); };
    c.photo_fetched = [b](const std::string& id, int w, int h, std::vector<uint8_t>& out) {
        return b->up.photo_fetched(id, w, h, out);
    };
    c.usb.host = &b->dac;
    c.usb.wrap = [](int fd) { return fp::make_libusb_io(fd); };
    fp::register_saf([b](const std::string& path) { return b->open(path); });
    fp::crashrec::arm(c.files);
    std::string crashed;
    if (fp::crashrec::take(c.files, crashed))
        __android_log_write(ANDROID_LOG_WARN, "fp-engine",
                            ("funeplayer: the last :player crash was while reading " + crashed).c_str());
    b->core = std::make_unique<fp::Core>(std::move(c));
    if (!b->core->start()) {
        fd::log_info("funeplayer: native core did not start\n");
        return drop(true);
    }
    return reinterpret_cast<jlong>(b);
}

jbyteArray core_take(JNIEnv* env, jclass, jlong handle)
{
    fp::w::Out m;
    if (!bound(handle)->core->take(m))
        return nullptr;
    return bytes_of(env, fp::w::encode(m));
}

void core_post(JNIEnv* env, jclass, jlong handle, jlong id, jbyteArray call)
{
    std::vector<uint8_t> b = bytes_in(env, call);
    fp::w::Call c;
    if (!fp::w::decode(b.data(), b.size(), c)) {
        bound(handle)->core->refuse(id, "call bytes");
        return;
    }
    bound(handle)->core->post(id, std::move(c));
}

void core_duck(JNIEnv*, jclass, jlong handle, jboolean on)
{
    bound(handle)->core->duck(on == JNI_TRUE);
}

void core_level(JNIEnv*, jclass, jlong handle, jint index)
{
    bound(handle)->core->level(index);
}

jbyteArray core_state(JNIEnv* env, jclass, jlong handle)
{
    return bytes_of(env, fp::w::encode(bound(handle)->core->state()));
}

jbyteArray core_items(JNIEnv* env, jclass, jlong handle)
{
    return bytes_of(env, fp::w::encode(bound(handle)->core->items()));
}

jbyteArray core_query(JNIEnv* env, jclass, jlong handle, jlong generation, jbyteArray query)
{
    std::vector<uint8_t> b = bytes_in(env, query);
    fp::w::Query q;
    if (!fp::w::decode(b.data(), b.size(), q)) {
        fail(env, "query bytes");
        return nullptr;
    }
    fp::w::Answer a;
    if (!bound(handle)->core->query(uint32_t(generation), q, a))
        return nullptr;
    return bytes_of(env, fp::w::encode(a));
}

jlongArray core_art(JNIEnv* env, jclass, jlong handle, jlong generation, jbyteArray ref, jint max_side)
{
    std::vector<uint8_t> b = bytes_in(env, ref);
    fp::w::ArtRef r;
    if (!fp::w::decode(b.data(), b.size(), r)) {
        fail(env, "art bytes");
        return nullptr;
    }
    fp::ArtFd a;
    if (!bound(handle)->core->art(uint32_t(generation), r, max_side, a))
        return nullptr;
    jlong v[3] = {a.fd, a.offset, a.length};
    jlongArray out = env->NewLongArray(3);
    if (out)
        env->SetLongArrayRegion(out, 0, 3, v);
    return out;
}

jbyteArray core_plays(JNIEnv* env, jclass, jlong handle, jlong log, jlong after)
{
    fp::w::Plays p;
    bound(handle)->core->shelf().plays(log, after, p);
    return bytes_of(env, fp::w::encode(p));
}

jbyteArray core_photo_artists(JNIEnv* env, jclass, jlong handle, jlong generation, jlong track, jbyteArray text)
{
    fp::w::PhotoArtists p;
    std::vector<uint8_t> b = text ? bytes_in(env, text) : std::vector<uint8_t>();
    if (!bound(handle)->core->shelf().photo_artists(uint32_t(generation), text == nullptr, track,
                                                    std::string(b.begin(), b.end()), p))
        return nullptr;
    return bytes_of(env, fp::w::encode(p));
}

jbyteArray core_photo_credits(JNIEnv* env, jclass, jlong handle)
{
    fp::w::PhotoCredits p;
    bound(handle)->core->shelf().photo_credits(p);
    return bytes_of(env, fp::w::encode(p));
}

jlongArray longs(JNIEnv* env, std::initializer_list<jlong> v)
{
    jlongArray out = env->NewLongArray(jsize(v.size()));
    if (out)
        env->SetLongArrayRegion(out, 0, jsize(v.size()), v.begin());
    return out;
}

jlongArray core_photo_kept(JNIEnv* env, jclass, jlong handle, jstring id, jlong crc, jint w, jint h)
{
    fp::ArtFd a;
    bound(handle)->core->shelf().photo_kept(text_in(env, id), uint32_t(crc), w, h, a);
    return longs(env, {a.fd, a.offset, a.length});
}

jlongArray core_photo_file(JNIEnv* env, jclass, jlong handle, jstring id, jlong crc, jint w, jint h)
{
    fp::ArtFd a;
    bool marked = false;
    fp::PhotoRes r = bound(handle)->core->shelf().photo(text_in(env, id), uint32_t(crc), w, h, a, marked);
    return longs(env, {jlong(r), marked ? 1 : 0, a.fd, a.offset, a.length});
}

jint core_lyric_put(JNIEnv* env, jclass, jlong handle, jlong track, jbyteArray text)
{
    std::vector<uint8_t> b = bytes_in(env, text);
    return jint(bound(handle)->core->shelf().lyric_put(track, std::string(b.begin(), b.end())));
}

jint core_lyric_del(JNIEnv*, jclass, jlong handle, jlong track)
{
    return jint(bound(handle)->core->shelf().lyric_del(track));
}

jint core_lyric_pick(JNIEnv* env, jclass, jlong handle, jlong track, jbyteArray text)
{
    std::vector<uint8_t> b = bytes_in(env, text);
    return jint(bound(handle)->core->shelf().lyric_pick(track, std::string(b.begin(), b.end())));
}

jboolean core_lyric_picked(JNIEnv*, jclass, jlong handle, jlong track)
{
    return bound(handle)->core->shelf().lyric_picked(track) ? JNI_TRUE : JNI_FALSE;
}

void core_added(JNIEnv*, jclass, jlong handle)
{
    bound(handle)->core->added_output();
}

void core_clear_preference(JNIEnv*, jclass, jlong handle)
{
    bound(handle)->core->clear_preference();
}

void core_usb_gone(JNIEnv* env, jclass, jlong handle, jstring name)
{
    bound(handle)->core->usb_gone(text_in(env, name));
}

void core_usb_attached(JNIEnv* env, jclass, jlong handle, jstring name)
{
    bound(handle)->core->usb_attached(text_in(env, name));
}

void core_usb_granted(JNIEnv* env, jclass, jlong handle, jstring name, jboolean take)
{
    bound(handle)->core->usb_granted(text_in(env, name), take == JNI_TRUE);
}

void core_sinks(JNIEnv* env, jclass, jlong handle, jboolean bt, jint bt_id, jstring bt_addr, jboolean wired,
                jbyteArray bt_outs, jbyteArray bonds)
{
    fp::Sinks s;
    s.bt = bt == JNI_TRUE;
    s.bt_id = bt_id;
    s.bt_addr = text_in(env, bt_addr);
    s.wired = wired == JNI_TRUE;
    std::vector<uint8_t> b = bytes_in(env, bt_outs);
    fp::w::Reader in(b.data(), b.size());
    int32_t n = in.i32();
    for (int32_t i = 0; i < n && in.ok(); i++) {
        fp::BtOut o;
        o.id = in.i32();
        o.addr = in.str();
        o.name = in.str();
        s.bt_outs.push_back(std::move(o));
    }
    if (n < 0 || !in.done()) {
        fail(env, "outs bytes");
        return;
    }
    if (bonds) {
        std::vector<uint8_t> k = bytes_in(env, bonds);
        fp::w::Reader kin(k.data(), k.size());
        int32_t m = kin.i32();
        for (int32_t i = 0; i < m && kin.ok(); i++)
            s.bonds.push_back(kin.str());
        if (m < 0 || !kin.done()) {
            fail(env, "bonds bytes");
            return;
        }
        s.bonds_known = true;
    }
    bound(handle)->core->sinks(s);
}

jboolean core_release_dac(JNIEnv*, jclass, jlong handle, jlong wait_ms)
{
    return bound(handle)->core->release_dac(wait_ms) ? JNI_TRUE : JNI_FALSE;
}

jboolean core_offers(JNIEnv*, jclass, jlong handle, jint offers, jlong wait_ms)
{
    bound(handle)->core->offers(uint8_t(offers));
    return bound(handle)->core->offers_taken(wait_ms) ? JNI_TRUE : JNI_FALSE;
}

std::vector<uint32_t> root_ids(JNIEnv* env, jintArray roots)
{
    std::vector<uint32_t> out;
    jsize n = roots ? env->GetArrayLength(roots) : 0;
    size_t count = n > 0 ? size_t(n) : 0;
    std::vector<jint> v(count);
    if (n > 0)
        env->GetIntArrayRegion(roots, 0, n, v.data());
    for (jint r : v)
        if (r >= 0)
            out.push_back(uint32_t(r));
    return out;
}

void core_ejected(JNIEnv* env, jclass, jlong handle, jintArray roots)
{
    bound(handle)->core->ejected(root_ids(env, roots));
}

void core_mounted(JNIEnv* env, jclass, jlong handle, jintArray roots)
{
    bound(handle)->core->mounted(root_ids(env, roots));
}

void core_track_routed(JNIEnv*, jclass, jlong handle, jint gen, jint id)
{
    fp::opensl_routed(int64_t(handle), int32_t(gen), int32_t(id));
}

const JNINativeMethod kMethods[] = {
    {"open", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;JLnet/seilent/funeplayer/engine/JniHost;I)J",
     reinterpret_cast<void*>(core_open)},
    {"take", "(J)[B", reinterpret_cast<void*>(core_take)},
    {"post", "(JJ[B)V", reinterpret_cast<void*>(core_post)},
    {"duck", "(JZ)V", reinterpret_cast<void*>(core_duck)},
    {"level", "(JI)V", reinterpret_cast<void*>(core_level)},
    {"state", "(J)[B", reinterpret_cast<void*>(core_state)},
    {"items", "(J)[B", reinterpret_cast<void*>(core_items)},
    {"query", "(JJ[B)[B", reinterpret_cast<void*>(core_query)},
    {"art", "(JJ[BI)[J", reinterpret_cast<void*>(core_art)},
    {"added", "(J)V", reinterpret_cast<void*>(core_added)},
    {"clearPreference", "(J)V", reinterpret_cast<void*>(core_clear_preference)},
    {"usbGone", "(JLjava/lang/String;)V", reinterpret_cast<void*>(core_usb_gone)},
    {"usbAttached", "(JLjava/lang/String;)V", reinterpret_cast<void*>(core_usb_attached)},
    {"usbGranted", "(JLjava/lang/String;Z)V", reinterpret_cast<void*>(core_usb_granted)},
    {"sinks", "(JZILjava/lang/String;Z[B[B)V", reinterpret_cast<void*>(core_sinks)},
    {"releaseDac", "(JJ)Z", reinterpret_cast<void*>(core_release_dac)},
    {"offers", "(JIJ)Z", reinterpret_cast<void*>(core_offers)},
    {"ejected", "(J[I)V", reinterpret_cast<void*>(core_ejected)},
    {"mounted", "(J[I)V", reinterpret_cast<void*>(core_mounted)},
    {"plays", "(JJJ)[B", reinterpret_cast<void*>(core_plays)},
    {"lyricPut", "(JJ[B)I", reinterpret_cast<void*>(core_lyric_put)},
    {"lyricDel", "(JJ)I", reinterpret_cast<void*>(core_lyric_del)},
    {"lyricPick", "(JJ[B)I", reinterpret_cast<void*>(core_lyric_pick)},
    {"lyricPicked", "(JJ)Z", reinterpret_cast<void*>(core_lyric_picked)},
    {"photoArtists", "(JJJ[B)[B", reinterpret_cast<void*>(core_photo_artists)},
    {"photoKept", "(JLjava/lang/String;JII)[J", reinterpret_cast<void*>(core_photo_kept)},
    {"photoFile", "(JLjava/lang/String;JII)[J", reinterpret_cast<void*>(core_photo_file)},
    {"photoCredits", "(J)[B", reinterpret_cast<void*>(core_photo_credits)},
    {"trackRouted", "(JII)V", reinterpret_cast<void*>(core_track_routed)},
};

}

#ifdef FP_ENGINE_LOG
namespace {

constexpr size_t kLineCap = 4000;

void route_engine_log()
{
    auto fail = [](const char* call) {
        __android_log_print(ANDROID_LOG_ERROR, "fp-engine", "route: %s: %s", call, strerror(errno));
    };
    int p[2];
    if (pipe2(p, O_CLOEXEC) != 0) {
        fail("pipe2");
        return;
    }
    if (fcntl(p[1], F_SETPIPE_SZ, 1 << 20) < 0)
        fail("F_SETPIPE_SZ");
    int fl = fcntl(p[1], F_GETFL);
    if (fl < 0 || fcntl(p[1], F_SETFL, fl | O_NONBLOCK) != 0) {
        fail(fl < 0 ? "F_GETFL" : "F_SETFL");
        close(p[0]);
        close(p[1]);
        return;
    }
    setvbuf(stdout, nullptr, _IOLBF, 0);
    setvbuf(stderr, nullptr, _IOLBF, 0);
    if (dup2(p[1], 1) < 0)
        fail("dup2 stdout");
    if (dup2(p[1], 2) < 0)
        fail("dup2 stderr");
    close(p[1]);
    fd::log_info_set(true);
    std::thread([r = p[0], fail]() {
        pthread_setname_np(pthread_self(), "fp-log");
        std::string line;
        char buf[1024];
        for (;;) {
            ssize_t n = read(r, buf, sizeof buf);
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0) {
                if (n < 0)
                    fail("read");
                if (!line.empty())
                    __android_log_write(ANDROID_LOG_INFO, "fp-engine", line.c_str());
                close(r);
                return;
            }
            for (ssize_t i = 0; i < n; i++) {
                if (buf[i] != '\n') {
                    line += buf[i];
                    if (line.size() < kLineCap)
                        continue;
                }
                __android_log_write(ANDROID_LOG_INFO, "fp-engine", line.c_str());
                line.clear();
            }
        }
    }).detach();
}

}
#endif

extern "C" JNIEXPORT jint JNI_OnLoad(JavaVM* vm, void*)
{
#ifdef FP_ENGINE_LOG
    route_engine_log();
#endif
    fp::crashrec::install();
    JNIEnv* env = nullptr;
    if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK)
        return JNI_ERR;
    if (pthread_key_create(&g_attached, detach) != 0)
        return JNI_ERR;
    jclass c = env->FindClass("net/seilent/funeplayer/engine/JniCore");
    if (!c || env->RegisterNatives(c, kMethods, jint(sizeof kMethods / sizeof kMethods[0])) != JNI_OK)
        return JNI_ERR;
    return JNI_VERSION_1_6;
}
