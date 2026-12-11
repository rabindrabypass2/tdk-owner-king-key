#include <jni.h>
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "encrypted_strings.hpp"

namespace {

// Global native gate state held in C++ memory
bool g_ch_opened[3] = {false, false, false};
bool g_unlocked = false;
bool g_integrity_ok = false;

jobject g_dialog = nullptr;
jobject g_title_tv = nullptr;
jobject g_join_btns[3] = {nullptr, nullptr, nullptr};
jobject g_unlock_btn = nullptr;

// SHA-256 (FIPS 180-4) for signing certificate verification
std::string sha256Hex(const uint8_t* data, size_t len) {
    static const uint32_t K[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
    };
    uint32_t H[8] = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };

    auto rotr = [](uint32_t x, uint32_t n) -> uint32_t {
        return (x >> n) | (x << (32u - n));
    };

    std::vector<uint8_t> msg(data, data + len);
    uint64_t bitLen = static_cast<uint64_t>(len) * 8ull;
    msg.push_back(0x80u);
    while ((msg.size() % 64u) != 56u) {
        msg.push_back(0x00u);
    }
    for (int i = 7; i >= 0; --i) {
        msg.push_back(static_cast<uint8_t>((bitLen >> (i * 8)) & 0xFFu));
    }

    for (size_t offset = 0; offset < msg.size(); offset += 64u) {
        uint32_t W[64];
        for (int i = 0; i < 16; ++i) {
            size_t j = offset + static_cast<size_t>(i * 4);
            W[i] = (static_cast<uint32_t>(msg[j]) << 24) |
                   (static_cast<uint32_t>(msg[j + 1]) << 16) |
                   (static_cast<uint32_t>(msg[j + 2]) << 8) |
                   static_cast<uint32_t>(msg[j + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            uint32_t s0 = rotr(W[i - 15], 7) ^ rotr(W[i - 15], 18) ^ (W[i - 15] >> 3);
            uint32_t s1 = rotr(W[i - 2], 17) ^ rotr(W[i - 2], 19) ^ (W[i - 2] >> 10);
            W[i] = W[i - 16] + s0 + W[i - 7] + s1;
        }
        uint32_t a = H[0], b = H[1], c = H[2], d = H[3];
        uint32_t e = H[4], f = H[5], g = H[6], h = H[7];
        for (int i = 0; i < 64; ++i) {
            uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            uint32_t ch = (e & f) ^ ((~e) & g);
            uint32_t temp1 = h + S1 + ch + K[i] + W[i];
            uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t temp2 = S0 + maj;
            h = g; g = f; f = e; e = d + temp1;
            d = c; c = b; b = a; a = temp1 + temp2;
        }
        H[0] += a; H[1] += b; H[2] += c; H[3] += d;
        H[4] += e; H[5] += f; H[6] += g; H[7] += h;
    }

    static const char HEX[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(64);
    for (int i = 0; i < 8; ++i) {
        for (int s = 28; s >= 0; s -= 4) {
            out.push_back(HEX[(H[i] >> s) & 0xFu]);
        }
    }
    return out;
}

bool constTimeEq(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    uint8_t diff = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        diff |= static_cast<uint8_t>(a[i] ^ b[i]);
    }
    return diff == 0;
}

bool clearEx(JNIEnv* env) {
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return true;
    }
    return false;
}

// Convert UTF-8 string into UTF-16 jchar string cleanly (supports supplementary emoji / math chars safely in JNI)
jstring toJString(JNIEnv* env, const std::string& utf8) {
    std::vector<jchar> utf16;
    utf16.reserve(utf8.size());
    size_t i = 0;
    const size_t n = utf8.size();
    while (i < n) {
        uint32_t cp = 0;
        uint8_t c = static_cast<uint8_t>(utf8[i]);
        if (c < 0x80u) {
            cp = c;
            i += 1;
        } else if ((c & 0xE0u) == 0xC0u && i + 1 < n) {
            cp = ((c & 0x1Fu) << 6) | (static_cast<uint8_t>(utf8[i + 1]) & 0x3Fu);
            i += 2;
        } else if ((c & 0xF0u) == 0xE0u && i + 2 < n) {
            cp = ((c & 0x0Fu) << 12) |
                 ((static_cast<uint8_t>(utf8[i + 1]) & 0x3Fu) << 6) |
                 (static_cast<uint8_t>(utf8[i + 2]) & 0x3Fu);
            i += 3;
        } else if ((c & 0xF8u) == 0xF0u && i + 3 < n) {
            cp = ((c & 0x07u) << 18) |
                 ((static_cast<uint8_t>(utf8[i + 1]) & 0x3Fu) << 12) |
                 ((static_cast<uint8_t>(utf8[i + 2]) & 0x3Fu) << 6) |
                 (static_cast<uint8_t>(utf8[i + 3]) & 0x3Fu);
            i += 4;
        } else {
            cp = 0xFFFDu;
            i += 1;
        }
        if (cp <= 0xFFFFu) {
            utf16.push_back(static_cast<jchar>(cp));
        } else {
            cp -= 0x10000u;
            utf16.push_back(static_cast<jchar>(0xD800u + (cp >> 10)));
            utf16.push_back(static_cast<jchar>(0xDC00u + (cp & 0x3FFu)));
        }
    }
    return env->NewString(utf16.data(), static_cast<jsize>(utf16.size()));
}

jstring decToJString(JNIEnv* env, const EncBlob& blob) {
    std::string s = decBlob(blob);
    jstring js = toJString(env, s);
    wipeStr(s);
    return js;
}

std::string fromJString(JNIEnv* env, jstring js) {
    if (!js) return "";
    const char* p = env->GetStringUTFChars(js, nullptr);
    if (!p) return "";
    std::string s(p);
    env->ReleaseStringUTFChars(js, p);
    return s;
}

void showToast(JNIEnv* env, jobject activity, const std::string& msgUtf8, jint duration) {
    jclass clsToast = env->FindClass("android/widget/Toast");
    if (!clsToast || clearEx(env)) return;
    jmethodID mMake = env->GetStaticMethodID(clsToast, "makeText",
        "(Landroid/content/Context;Ljava/lang/CharSequence;I)Landroid/widget/Toast;");
    jmethodID mShow = env->GetMethodID(clsToast, "show", "()V");
    if (mMake && mShow && !clearEx(env)) {
        jstring jMsg = toJString(env, msgUtf8);
        jobject toastObj = env->CallStaticObjectMethod(clsToast, mMake, activity, jMsg, duration);
        if (!clearEx(env) && toastObj) {
            env->CallVoidMethod(toastObj, mShow);
            clearEx(env);
            env->DeleteLocalRef(toastObj);
        }
        env->DeleteLocalRef(jMsg);
    }
    env->DeleteLocalRef(clsToast);
}

bool verifyAppIntegrity(JNIEnv* env, jobject activity) {
    if (!activity) return false;
    jclass clsAct = env->GetObjectClass(activity);
    if (!clsAct) return false;

    // 1. Package name check
    jmethodID mGetPkg = env->GetMethodID(clsAct, "getPackageName", "()Ljava/lang/String;");
    jstring jPkg = mGetPkg ? static_cast<jstring>(env->CallObjectMethod(activity, mGetPkg)) : nullptr;
    if (clearEx(env) || !jPkg) {
        env->DeleteLocalRef(clsAct);
        return false;
    }
    std::string pkg = fromJString(env, jPkg);
    std::string expPkg = decBlob(STR_PKG_NAME);
    bool pkgOk = constTimeEq(pkg, expPkg);
    wipeStr(expPkg);
    if (!pkgOk) {
        env->DeleteLocalRef(jPkg);
        env->DeleteLocalRef(clsAct);
        return false;
    }

    // 2. PackageManager & Application label check
    jmethodID mGetPm = env->GetMethodID(clsAct, "getPackageManager", "()Landroid/content/pm/PackageManager;");
    jmethodID mGetAi = env->GetMethodID(clsAct, "getApplicationInfo", "()Landroid/content/pm/ApplicationInfo;");
    jobject pm = mGetPm ? env->CallObjectMethod(activity, mGetPm) : nullptr;
    jobject ai = mGetAi ? env->CallObjectMethod(activity, mGetAi) : nullptr;
    if (clearEx(env) || !pm || !ai) {
        if (pm) env->DeleteLocalRef(pm);
        if (ai) env->DeleteLocalRef(ai);
        env->DeleteLocalRef(jPkg);
        env->DeleteLocalRef(clsAct);
        return false;
    }

    jclass clsAi = env->GetObjectClass(ai);
    jmethodID mLoadLabel = env->GetMethodID(clsAi, "loadLabel", "(Landroid/content/pm/PackageManager;)Ljava/lang/CharSequence;");
    jobject csLabel = mLoadLabel ? env->CallObjectMethod(ai, mLoadLabel, pm) : nullptr;
    bool labelOk = false;
    if (!clearEx(env) && csLabel) {
        jclass clsCs = env->GetObjectClass(csLabel);
        jmethodID mToStr = env->GetMethodID(clsCs, "toString", "()Ljava/lang/String;");
        jstring jLabel = mToStr ? static_cast<jstring>(env->CallObjectMethod(csLabel, mToStr)) : nullptr;
        if (!clearEx(env) && jLabel) {
            std::string actLabel = fromJString(env, jLabel);
            std::string expLabel = decBlob(STR_APP_LABEL);
            labelOk = constTimeEq(actLabel, expLabel);
            wipeStr(expLabel);
            env->DeleteLocalRef(jLabel);
        }
        env->DeleteLocalRef(clsCs);
        env->DeleteLocalRef(csLabel);
    }
    env->DeleteLocalRef(clsAi);
    env->DeleteLocalRef(ai);
    if (!labelOk) {
        env->DeleteLocalRef(pm);
        env->DeleteLocalRef(jPkg);
        env->DeleteLocalRef(clsAct);
        return false;
    }

    // 3. Signing certificate SHA-256 check
    jclass clsVer = env->FindClass("android/os/Build$VERSION");
    jfieldID fSdk = clsVer ? env->GetStaticFieldID(clsVer, "SDK_INT", "I") : nullptr;
    jint sdk = (clsVer && fSdk) ? env->GetStaticIntField(clsVer, fSdk) : 23;
    if (clsVer) env->DeleteLocalRef(clsVer);

    jclass clsPm = env->GetObjectClass(pm);
    jmethodID mGetPkgInfo = env->GetMethodID(clsPm, "getPackageInfo", "(Ljava/lang/String;I)Landroid/content/pm/PackageInfo;");
    jint flags = (sdk >= 28) ? 0x08000000 : 64; // GET_SIGNING_CERTIFICATES vs GET_SIGNATURES
    jobject pkgInfo = (mGetPkgInfo) ? env->CallObjectMethod(pm, mGetPkgInfo, jPkg, flags) : nullptr;
    bool certOk = false;
    if (!clearEx(env) && pkgInfo) {
        jclass clsPi = env->GetObjectClass(pkgInfo);
        jbyteArray certBytes = nullptr;

        if (sdk >= 28) {
            jfieldID fSigningInfo = env->GetFieldID(clsPi, "signingInfo", "Landroid/content/pm/SigningInfo;");
            jobject signingInfo = fSigningInfo ? env->GetObjectField(pkgInfo, fSigningInfo) : nullptr;
            if (!clearEx(env) && signingInfo) {
                jclass clsSi = env->GetObjectClass(signingInfo);
                jmethodID mGetSigners = env->GetMethodID(clsSi, "getApkContentsSigners", "()[Landroid/content/pm/Signature;");
                jobjectArray signers = mGetSigners ? static_cast<jobjectArray>(env->CallObjectMethod(signingInfo, mGetSigners)) : nullptr;
                if (!clearEx(env) && signers && env->GetArrayLength(signers) > 0) {
                    jobject sig0 = env->GetObjectArrayElement(signers, 0);
                    if (sig0) {
                        jclass clsSig = env->GetObjectClass(sig0);
                        jmethodID mToBytes = env->GetMethodID(clsSig, "toByteArray", "()[B");
                        certBytes = static_cast<jbyteArray>(env->CallObjectMethod(sig0, mToBytes));
                        clearEx(env);
                        env->DeleteLocalRef(clsSig);
                        env->DeleteLocalRef(sig0);
                    }
                    env->DeleteLocalRef(signers);
                }
                env->DeleteLocalRef(clsSi);
                env->DeleteLocalRef(signingInfo);
            }
        } else {
            jfieldID fSigs = env->GetFieldID(clsPi, "signatures", "[Landroid/content/pm/Signature;");
            jobjectArray sigs = fSigs ? static_cast<jobjectArray>(env->GetObjectField(pkgInfo, fSigs)) : nullptr;
            if (!clearEx(env) && sigs && env->GetArrayLength(sigs) > 0) {
                jobject sig0 = env->GetObjectArrayElement(sigs, 0);
                if (sig0) {
                    jclass clsSig = env->GetObjectClass(sig0);
                    jmethodID mToBytes = env->GetMethodID(clsSig, "toByteArray", "()[B");
                    certBytes = static_cast<jbyteArray>(env->CallObjectMethod(sig0, mToBytes));
                    clearEx(env);
                    env->DeleteLocalRef(clsSig);
                    env->DeleteLocalRef(sig0);
                }
                env->DeleteLocalRef(sigs);
            }
        }

        if (certBytes) {
            jsize certLen = env->GetArrayLength(certBytes);
            jbyte* rawCert = env->GetByteArrayElements(certBytes, nullptr);
            if (rawCert && certLen > 0) {
                std::string gotHash = sha256Hex(reinterpret_cast<const uint8_t*>(rawCert), static_cast<size_t>(certLen));
                std::string expHash = decBlob(STR_CERT_SHA);
                certOk = constTimeEq(gotHash, expHash);
                wipeStr(gotHash);
                wipeStr(expHash);
                env->ReleaseByteArrayElements(certBytes, rawCert, JNI_ABORT);
            }
            env->DeleteLocalRef(certBytes);
        }

        env->DeleteLocalRef(clsPi);
        env->DeleteLocalRef(pkgInfo);
    }

    env->DeleteLocalRef(clsPm);
    env->DeleteLocalRef(pm);
    env->DeleteLocalRef(jPkg);
    env->DeleteLocalRef(clsAct);

    g_integrity_ok = certOk;
    return certOk;
}

int dpToPx(float density, int dp) {
    return static_cast<int>(static_cast<float>(dp) * density + 0.5f);
}

jobject makeRoundedDrawable(JNIEnv* env, jint fillColor, jint strokeWidthPx, jint strokeColor, jfloat radiusPx) {
    jclass clsGd = env->FindClass("android/graphics/drawable/GradientDrawable");
    jmethodID mInit = env->GetMethodID(clsGd, "<init>", "()V");
    jmethodID mShape = env->GetMethodID(clsGd, "setShape", "(I)V");
    jmethodID mColor = env->GetMethodID(clsGd, "setColor", "(I)V");
    jmethodID mStroke = env->GetMethodID(clsGd, "setStroke", "(II)V");
    jmethodID mRadius = env->GetMethodID(clsGd, "setCornerRadius", "(F)V");

    jobject gd = env->NewObject(clsGd, mInit);
    env->CallVoidMethod(gd, mShape, 0); // GradientDrawable.RECTANGLE
    env->CallVoidMethod(gd, mColor, fillColor);
    if (strokeWidthPx > 0) {
        env->CallVoidMethod(gd, mStroke, strokeWidthPx, strokeColor);
    }
    env->CallVoidMethod(gd, mRadius, radiusPx);
    clearEx(env);
    env->DeleteLocalRef(clsGd);
    return gd;
}

jobject makeTextView(JNIEnv* env, jobject ctx, jstring text, jint color, jfloat sizeSp, bool bold, jfloat letterSpacing, jint gravity) {
    jclass clsTv = env->FindClass("android/widget/TextView");
    jmethodID mInit = env->GetMethodID(clsTv, "<init>", "(Landroid/content/Context;)V");
    jobject tv = env->NewObject(clsTv, mInit, ctx);
    env->CallVoidMethod(tv, env->GetMethodID(clsTv, "setText", "(Ljava/lang/CharSequence;)V"), text);
    env->CallVoidMethod(tv, env->GetMethodID(clsTv, "setTextColor", "(I)V"), color);
    env->CallVoidMethod(tv, env->GetMethodID(clsTv, "setTextSize", "(F)V"), sizeSp);
    if (bold) {
        env->CallVoidMethod(tv, env->GetMethodID(clsTv, "setTypeface", "(Landroid/graphics/Typeface;I)V"), nullptr, 1);
    }
    if (letterSpacing > 0.0f) {
        env->CallVoidMethod(tv, env->GetMethodID(clsTv, "setLetterSpacing", "(F)V"), letterSpacing);
    }
    env->CallVoidMethod(tv, env->GetMethodID(clsTv, "setGravity", "(I)V"), gravity);
    clearEx(env);
    env->DeleteLocalRef(clsTv);
    return tv;
}

jobject makeStyledButton(JNIEnv* env, jobject ctx, jstring text, jobject bgDrawable, jint textColor, jfloat textSizeSp, bool bold) {
    jclass clsBtn = env->FindClass("android/widget/Button");
    jmethodID mInit = env->GetMethodID(clsBtn, "<init>", "(Landroid/content/Context;)V");
    jobject btn = env->NewObject(clsBtn, mInit, ctx);
    env->CallVoidMethod(btn, env->GetMethodID(clsBtn, "setText", "(Ljava/lang/CharSequence;)V"), text);
    env->CallVoidMethod(btn, env->GetMethodID(clsBtn, "setBackground", "(Landroid/graphics/drawable/Drawable;)V"), bgDrawable);
    env->CallVoidMethod(btn, env->GetMethodID(clsBtn, "setAllCaps", "(Z)V"), JNI_FALSE);
    env->CallVoidMethod(btn, env->GetMethodID(clsBtn, "setTextColor", "(I)V"), textColor);
    env->CallVoidMethod(btn, env->GetMethodID(clsBtn, "setTextSize", "(F)V"), textSizeSp);
    env->CallVoidMethod(btn, env->GetMethodID(clsBtn, "setStateListAnimator", "(Landroid/animation/StateListAnimator;)V"), nullptr);
    env->CallVoidMethod(btn, env->GetMethodID(clsBtn, "setPadding", "(IIII)V"), 0, 0, 0, 0);
    if (bold) {
        env->CallVoidMethod(btn, env->GetMethodID(clsBtn, "setTypeface", "(Landroid/graphics/Typeface;I)V"), nullptr, 1);
    }
    clearEx(env);
    env->DeleteLocalRef(clsBtn);
    return btn;
}

void attachLayoutParams(JNIEnv* env, jobject parent, jobject child, jint w, jint h, jint bottomMarginPx) {
    jclass clsLl = env->FindClass("android/widget/LinearLayout");
    jclass clsLp = env->FindClass("android/widget/LinearLayout$LayoutParams");
    jmethodID mLpInit = env->GetMethodID(clsLp, "<init>", "(II)V");
    jobject lp = env->NewObject(clsLp, mLpInit, w, h);
    if (bottomMarginPx > 0) {
        env->SetIntField(lp, env->GetFieldID(clsLp, "bottomMargin", "I"), bottomMarginPx);
    }
    env->CallVoidMethod(parent, env->GetMethodID(clsLl, "addView", "(Landroid/view/View;Landroid/view/ViewGroup$LayoutParams;)V"), child, lp);
    clearEx(env);
    env->DeleteLocalRef(lp);
    env->DeleteLocalRef(clsLp);
    env->DeleteLocalRef(clsLl);
}

int firstUnjoinedIndex() {
    for (int i = 0; i < 3; ++i) {
        if (!g_ch_opened[i]) return i;
    }
    return -1;
}

void updateUnlockButtonUi(JNIEnv* env) {
    if (!g_unlock_btn) return;
    bool ready = (firstUnjoinedIndex() == -1);
    jclass clsBtn = env->FindClass("android/widget/Button");
    jstring jText = ready ? decToJString(env, STR_UNLOCK_READY) : decToJString(env, STR_UNLOCK_LOCKED);
    env->CallVoidMethod(g_unlock_btn, env->GetMethodID(clsBtn, "setAlpha", "(F)V"), ready ? 1.0f : 0.45f);
    env->CallVoidMethod(g_unlock_btn, env->GetMethodID(clsBtn, "setText", "(Ljava/lang/CharSequence;)V"), jText);
    clearEx(env);
    env->DeleteLocalRef(jText);
    env->DeleteLocalRef(clsBtn);
}

void clearGlobalRefs(JNIEnv* env) {
    if (g_title_tv) {
        jclass clsView = env->FindClass("android/view/View");
        env->CallVoidMethod(g_title_tv, env->GetMethodID(clsView, "clearAnimation", "()V"));
        clearEx(env);
        env->DeleteLocalRef(clsView);
        env->DeleteGlobalRef(g_title_tv);
        g_title_tv = nullptr;
    }
    if (g_dialog) {
        jclass clsDlg = env->FindClass("android/app/Dialog");
        jboolean showing = env->CallBooleanMethod(g_dialog, env->GetMethodID(clsDlg, "isShowing", "()Z"));
        if (!clearEx(env) && showing == JNI_TRUE) {
            env->CallVoidMethod(g_dialog, env->GetMethodID(clsDlg, "dismiss", "()V"));
            clearEx(env);
        }
        env->DeleteLocalRef(clsDlg);
        env->DeleteGlobalRef(g_dialog);
        g_dialog = nullptr;
    }
    for (int i = 0; i < 3; ++i) {
        if (g_join_btns[i]) {
            env->DeleteGlobalRef(g_join_btns[i]);
            g_join_btns[i] = nullptr;
        }
    }
    if (g_unlock_btn) {
        env->DeleteGlobalRef(g_unlock_btn);
        g_unlock_btn = nullptr;
    }
}

void finishActivityClean(JNIEnv* env, jobject activity) {
    if (!activity) return;
    jclass clsAct = env->GetObjectClass(activity);
    jmethodID mFinish = env->GetMethodID(clsAct, "finishAffinity", "()V");
    if (mFinish) {
        env->CallVoidMethod(activity, mFinish);
        clearEx(env);
    }
    env->DeleteLocalRef(clsAct);
}

// Native methods wired via RegisterNatives
void nativeReset(JNIEnv* env, jclass) {
    g_unlocked = false;
    g_ch_opened[0] = false;
    g_ch_opened[1] = false;
    g_ch_opened[2] = false;
    clearGlobalRefs(env);
}

jboolean nativeIsUnlocked(JNIEnv*, jclass) {
    return (g_unlocked && g_integrity_ok) ? JNI_TRUE : JNI_FALSE;
}

jstring nativeGetBypassScript(JNIEnv* env, jclass, jobject activity) {
    if (!g_unlocked || !g_integrity_ok) {
        return toJString(env, "");
    }
    (void)activity;
    return decToJString(env, STR_BYPASS_JS);
}

void nativeBackOnGate(JNIEnv* env, jclass, jobject activity) {
    clearGlobalRefs(env);
    finishActivityClean(env, activity);
}

void nativeAction(JNIEnv* env, jclass, jobject activity, jint actionCode) {
    if (!activity) return;
    if (!g_integrity_ok && !verifyAppIntegrity(env, activity)) {
        std::string tamper = decBlob(STR_TOAST_TAMPER);
        showToast(env, activity, tamper, 1);
        wipeStr(tamper);
        clearGlobalRefs(env);
        finishActivityClean(env, activity);
        return;
    }

    jclass clsAct = env->GetObjectClass(activity);

    if (actionCode >= 0 && actionCode <= 2) {
        const EncBlob& urlBlob = (actionCode == 0) ? STR_TG_1 : ((actionCode == 1) ? STR_TG_2 : STR_TG_3);
        jstring jUrl = decToJString(env, urlBlob);
        jmethodID mOpen = env->GetMethodID(clsAct, "openExternalUrl", "(Ljava/lang/String;)Z");
        jboolean opened = mOpen ? env->CallBooleanMethod(activity, mOpen, jUrl) : JNI_FALSE;
        clearEx(env);
        env->DeleteLocalRef(jUrl);

        if (opened == JNI_TRUE) {
            g_ch_opened[actionCode] = true;
            if (g_join_btns[actionCode]) {
                std::string pfx = decBlob(STR_OPENED_PFX);
                std::string sfx = decBlob(STR_OPENED_SFX);
                std::string lbl = pfx + std::to_string(actionCode + 1) + sfx;
                wipeStr(pfx);
                wipeStr(sfx);
                jstring jLbl = toJString(env, lbl);
                wipeStr(lbl);
                jclass clsBtn = env->FindClass("android/widget/Button");
                env->CallVoidMethod(g_join_btns[actionCode], env->GetMethodID(clsBtn, "setText", "(Ljava/lang/CharSequence;)V"), jLbl);
                clearEx(env);
                env->DeleteLocalRef(jLbl);
                env->DeleteLocalRef(clsBtn);
            }
            updateUnlockButtonUi(env);
        } else {
            std::string noTg = decBlob(STR_TOAST_NO_TG);
            showToast(env, activity, noTg, 1);
            wipeStr(noTg);
        }
    } else if (actionCode == 3) {
        int missing = firstUnjoinedIndex();
        if (missing != -1) {
            std::string pfx = decBlob(STR_TOAST_JOIN_PFX);
            std::string sfx = decBlob(STR_TOAST_JOIN_SFX);
            std::string msg = pfx + std::to_string(missing + 1) + sfx;
            wipeStr(pfx);
            wipeStr(sfx);
            showToast(env, activity, msg, 0);
            wipeStr(msg);
        } else {
            if (!verifyAppIntegrity(env, activity)) {
                std::string tamper = decBlob(STR_TOAST_TAMPER);
                showToast(env, activity, tamper, 1);
                wipeStr(tamper);
                clearGlobalRefs(env);
                finishActivityClean(env, activity);
            } else {
                g_unlocked = true;
                clearGlobalRefs(env);
                jstring jTarget = decToJString(env, STR_TARGET_URL);
                jmethodID mUnlock = env->GetMethodID(clsAct, "onGateUnlocked", "(Ljava/lang/String;)V");
                if (mUnlock) {
                    env->CallVoidMethod(activity, mUnlock, jTarget);
                    clearEx(env);
                }
                env->DeleteLocalRef(jTarget);
                std::string okMsg = decBlob(STR_TOAST_UNLOCKED);
                showToast(env, activity, okMsg, 0);
                wipeStr(okMsg);
            }
        }
    } else if (actionCode == 4) {
        clearGlobalRefs(env);
        finishActivityClean(env, activity);
    }

    env->DeleteLocalRef(clsAct);
}

void nativeShowGate(JNIEnv* env, jclass, jobject activity) {
    if (!activity) return;
    if (!verifyAppIntegrity(env, activity)) {
        std::string tamper = decBlob(STR_TOAST_TAMPER);
        showToast(env, activity, tamper, 1);
        wipeStr(tamper);
        clearGlobalRefs(env);
        finishActivityClean(env, activity);
        return;
    }

    if (g_dialog) {
        jclass clsDlg = env->FindClass("android/app/Dialog");
        jboolean showing = env->CallBooleanMethod(g_dialog, env->GetMethodID(clsDlg, "isShowing", "()Z"));
        env->DeleteLocalRef(clsDlg);
        if (!clearEx(env) && showing == JNI_TRUE) {
            return;
        }
    }
    clearGlobalRefs(env);
    g_unlocked = false;

    jclass clsAct = env->GetObjectClass(activity);
    jobject res = env->CallObjectMethod(activity, env->GetMethodID(clsAct, "getResources", "()Landroid/content/res/Resources;"));
    jclass clsRes = env->GetObjectClass(res);
    jobject dm = env->CallObjectMethod(res, env->GetMethodID(clsRes, "getDisplayMetrics", "()Landroid/util/DisplayMetrics;"));
    jclass clsDm = env->GetObjectClass(dm);
    jfloat density = env->GetFloatField(dm, env->GetFieldID(clsDm, "density", "F"));
    jint widthPx = env->GetIntField(dm, env->GetFieldID(clsDm, "widthPixels", "I"));
    clearEx(env);
    env->DeleteLocalRef(clsDm);
    env->DeleteLocalRef(dm);
    env->DeleteLocalRef(clsRes);
    env->DeleteLocalRef(res);

    // Root LinearLayout container with dark rounded fill & red border
    jclass clsLl = env->FindClass("android/widget/LinearLayout");
    jobject root = env->NewObject(clsLl, env->GetMethodID(clsLl, "<init>", "(Landroid/content/Context;)V"), activity);
    env->CallVoidMethod(root, env->GetMethodID(clsLl, "setOrientation", "(I)V"), 1); // VERTICAL
    env->CallVoidMethod(root, env->GetMethodID(clsLl, "setGravity", "(I)V"), 1);     // CENTER_HORIZONTAL
    jint pad22 = dpToPx(density, 22);
    env->CallVoidMethod(root, env->GetMethodID(clsLl, "setPadding", "(IIII)V"), pad22, pad22, pad22, pad22);
    jobject boxBg = makeRoundedDrawable(env, static_cast<jint>(0xFF121216u), dpToPx(density, 2), static_cast<jint>(0xFFFF1E1Eu), static_cast<jfloat>(dpToPx(density, 24)));
    env->CallVoidMethod(root, env->GetMethodID(clsLl, "setBackground", "(Landroid/graphics/drawable/Drawable;)V"), boxBg);
    env->DeleteLocalRef(boxBg);

    // Title with blinking red animation
    jstring jTitle = decToJString(env, STR_TITLE);
    jobject tvTitle = makeTextView(env, activity, jTitle, static_cast<jint>(0xFFFF1E1Eu), 25.0f, true, 0.12f, 17);
    env->DeleteLocalRef(jTitle);
    attachLayoutParams(env, root, tvTitle, -2, -2, dpToPx(density, 6));

    jclass clsAlpha = env->FindClass("android/view/animation/AlphaAnimation");
    jobject anim = env->NewObject(clsAlpha, env->GetMethodID(clsAlpha, "<init>", "(FF)V"), 1.0f, 0.15f);
    env->CallVoidMethod(anim, env->GetMethodID(clsAlpha, "setDuration", "(J)V"), static_cast<jlong>(550));
    env->CallVoidMethod(anim, env->GetMethodID(clsAlpha, "setRepeatMode", "(I)V"), 2);   // REVERSE
    env->CallVoidMethod(anim, env->GetMethodID(clsAlpha, "setRepeatCount", "(I)V"), -1); // INFINITE
    jclass clsView = env->FindClass("android/view/View");
    env->CallVoidMethod(tvTitle, env->GetMethodID(clsView, "startAnimation", "(Landroid/view/animation/Animation;)V"), anim);
    env->DeleteLocalRef(clsView);
    env->DeleteLocalRef(anim);
    env->DeleteLocalRef(clsAlpha);
    g_title_tv = env->NewGlobalRef(tvTitle);
    env->DeleteLocalRef(tvTitle);

    // Subtitle & description
    jstring jSub = decToJString(env, STR_SUBTITLE);
    jobject tvSub = makeTextView(env, activity, jSub, static_cast<jint>(0xFFE0E0E0u), 12.0f, true, 0.08f, 17);
    env->DeleteLocalRef(jSub);
    attachLayoutParams(env, root, tvSub, -2, -2, dpToPx(density, 8));
    env->DeleteLocalRef(tvSub);

    jstring jDesc = decToJString(env, STR_DESC);
    jobject tvDesc = makeTextView(env, activity, jDesc, static_cast<jint>(0xFFA0A0ACu), 13.0f, false, 0.0f, 17);
    env->DeleteLocalRef(jDesc);
    attachLayoutParams(env, root, tvDesc, -2, -2, dpToPx(density, 18));
    env->DeleteLocalRef(tvDesc);

    jclass clsViewBtn = env->FindClass("android/view/View");
    jmethodID mMakeClick = env->GetMethodID(clsAct, "makeActionClickListener", "(I)Landroid/view/View$OnClickListener;");
    jmethodID mSetClick = env->GetMethodID(clsViewBtn, "setOnClickListener", "(Landroid/view/View$OnClickListener;)V");

    // 3 blue curved Telegram channel buttons
    const EncBlob* chBlobs[3] = {&STR_CH1, &STR_CH2, &STR_CH3};
    for (int i = 0; i < 3; ++i) {
        jstring jCh;
        if (g_ch_opened[i]) {
            std::string pfx = decBlob(STR_OPENED_PFX);
            std::string sfx = decBlob(STR_OPENED_SFX);
            std::string lbl = pfx + std::to_string(i + 1) + sfx;
            wipeStr(pfx);
            wipeStr(sfx);
            jCh = toJString(env, lbl);
            wipeStr(lbl);
        } else {
            jCh = decToJString(env, *chBlobs[i]);
        }
        jobject btnBg = makeRoundedDrawable(env, static_cast<jint>(0xFF0088CCu), dpToPx(density, 1), static_cast<jint>(0xFF38B6FFu), static_cast<jfloat>(dpToPx(density, 28)));
        jobject btn = makeStyledButton(env, activity, jCh, btnBg, static_cast<jint>(0xFFFFFFFFu), 14.0f, true);
        env->DeleteLocalRef(btnBg);
        env->DeleteLocalRef(jCh);
        attachLayoutParams(env, root, btn, -1, dpToPx(density, 46), dpToPx(density, (i == 2) ? 14 : 10));

        jobject listener = env->CallObjectMethod(activity, mMakeClick, i);
        env->CallVoidMethod(btn, mSetClick, listener);
        env->DeleteLocalRef(listener);
        g_join_btns[i] = env->NewGlobalRef(btn);
        env->DeleteLocalRef(btn);
    }

    // Unlock button
    jstring jUnk = decToJString(env, STR_UNLOCK_LOCKED);
    jobject unkBg = makeRoundedDrawable(env, static_cast<jint>(0xFF00C853u), 0, 0, static_cast<jfloat>(dpToPx(density, 28)));
    jobject btnUnlock = makeStyledButton(env, activity, jUnk, unkBg, static_cast<jint>(0xFFFFFFFFu), 14.0f, true);
    env->DeleteLocalRef(unkBg);
    env->DeleteLocalRef(jUnk);
    attachLayoutParams(env, root, btnUnlock, -1, dpToPx(density, 46), dpToPx(density, 10));
    jobject unkListener = env->CallObjectMethod(activity, mMakeClick, 3);
    env->CallVoidMethod(btnUnlock, mSetClick, unkListener);
    env->DeleteLocalRef(unkListener);
    g_unlock_btn = env->NewGlobalRef(btnUnlock);
    env->DeleteLocalRef(btnUnlock);
    updateUnlockButtonUi(env);

    // Exit button
    jstring jExit = decToJString(env, STR_EXIT);
    jobject exitBg = makeRoundedDrawable(env, static_cast<jint>(0xFF1E1E24u), dpToPx(density, 1), static_cast<jint>(0xFF3A3A44u), static_cast<jfloat>(dpToPx(density, 28)));
    jobject btnExit = makeStyledButton(env, activity, jExit, exitBg, static_cast<jint>(0xFFFF5252u), 13.0f, false);
    env->DeleteLocalRef(exitBg);
    env->DeleteLocalRef(jExit);
    attachLayoutParams(env, root, btnExit, -1, dpToPx(density, 40), 0);
    jobject exitListener = env->CallObjectMethod(activity, mMakeClick, 4);
    env->CallVoidMethod(btnExit, mSetClick, exitListener);
    env->DeleteLocalRef(exitListener);
    env->DeleteLocalRef(btnExit);

    // Create & show Dialog
    jclass clsDlg = env->FindClass("android/app/Dialog");
    jobject dlg = env->NewObject(clsDlg, env->GetMethodID(clsDlg, "<init>", "(Landroid/content/Context;)V"), activity);
    env->CallBooleanMethod(dlg, env->GetMethodID(clsDlg, "requestWindowFeature", "(I)Z"), 1);
    env->CallVoidMethod(dlg, env->GetMethodID(clsDlg, "setContentView", "(Landroid/view/View;)V"), root);
    env->CallVoidMethod(dlg, env->GetMethodID(clsDlg, "setCancelable", "(Z)V"), JNI_FALSE);
    env->CallVoidMethod(dlg, env->GetMethodID(clsDlg, "setCanceledOnTouchOutside", "(Z)V"), JNI_FALSE);

    jobject win = env->CallObjectMethod(dlg, env->GetMethodID(clsDlg, "getWindow", "()Landroid/view/Window;"));
    if (win) {
        jclass clsWin = env->GetObjectClass(win);
        jclass clsCd = env->FindClass("android/graphics/drawable/ColorDrawable");
        jobject trans = env->NewObject(clsCd, env->GetMethodID(clsCd, "<init>", "(I)V"), 0);
        env->CallVoidMethod(win, env->GetMethodID(clsWin, "setBackgroundDrawable", "(Landroid/graphics/drawable/Drawable;)V"), trans);
        jint dlgW = static_cast<jint>(static_cast<float>(widthPx) * 0.88f);
        env->CallVoidMethod(win, env->GetMethodID(clsWin, "setLayout", "(II)V"), dlgW, -2);
        env->DeleteLocalRef(trans);
        env->DeleteLocalRef(clsCd);
        env->DeleteLocalRef(clsWin);
        env->DeleteLocalRef(win);
    }

    jmethodID mMakeBack = env->GetMethodID(clsAct, "makeBackKeyListener", "()Landroid/content/DialogInterface$OnKeyListener;");
    if (mMakeBack) {
        jobject backListener = env->CallObjectMethod(activity, mMakeBack);
        if (backListener) {
            env->CallVoidMethod(dlg, env->GetMethodID(clsDlg, "setOnKeyListener", "(Landroid/content/DialogInterface$OnKeyListener;)V"), backListener);
            env->DeleteLocalRef(backListener);
        }
    }

    g_dialog = env->NewGlobalRef(dlg);
    env->CallVoidMethod(dlg, env->GetMethodID(clsDlg, "show", "()V"));
    clearEx(env);

    env->DeleteLocalRef(clsViewBtn);
    env->DeleteLocalRef(dlg);
    env->DeleteLocalRef(clsDlg);
    env->DeleteLocalRef(root);
    env->DeleteLocalRef(clsLl);
    env->DeleteLocalRef(clsAct);
}

const JNINativeMethod kMethods[] = {
    {"nReset", "()V", reinterpret_cast<void*>(nativeReset)},
    {"nOk", "()Z", reinterpret_cast<void*>(nativeIsUnlocked)},
    {"nShow", "(Lcom/tdkowner/kingkey/MainActivity;)V", reinterpret_cast<void*>(nativeShowGate)},
    {"nAct", "(Lcom/tdkowner/kingkey/MainActivity;I)V", reinterpret_cast<void*>(nativeAction)},
    {"nBack", "(Lcom/tdkowner/kingkey/MainActivity;)V", reinterpret_cast<void*>(nativeBackOnGate)},
    {"nJs", "(Lcom/tdkowner/kingkey/MainActivity;)Ljava/lang/String;", reinterpret_cast<void*>(nativeGetBypassScript)},
};

} // namespace

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void*) {
    JNIEnv* env = nullptr;
    if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK || !env) {
        return JNI_ERR;
    }
    jclass cls = env->FindClass("com/tdkowner/kingkey/NativeGate");
    if (!cls) {
        return JNI_ERR;
    }
    if (env->RegisterNatives(cls, kMethods, sizeof(kMethods) / sizeof(kMethods[0])) != 0) {
        env->DeleteLocalRef(cls);
        return JNI_ERR;
    }
    env->DeleteLocalRef(cls);
    return JNI_VERSION_1_6;
}
