// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#ifdef __ANDROID__

#include <cstdlib>
#include <string>
#include <vector>

#include <android/log.h>
#include <jni.h>
#include <sys/stat.h>

#include <QCoreApplication>
#include <QMetaObject>
#include <QString>

#include "common/frame_test_switches.h"
#include "common/file_util.h"
#include "core/custom_tex/delete.h"
#include "frame_xr/input/mouse_feed.h"

int LaunchQtFrontend(int argc, char* argv[]);
void SetQuestAndroidContext(void* vm, void* activity);

namespace {

constexpr const char* kLogTag = "AzaharQuest";

std::string FromJString(JNIEnv* env, jstring s) {
    if (!s) {
        return {};
    }
    const char* utf = env->GetStringUTFChars(s, nullptr);
    std::string out = utf ? utf : "";
    if (utf) {
        env->ReleaseStringUTFChars(s, utf);
    }
    return out;
}

void QtLogToLogcat(QtMsgType type, const QMessageLogContext&, const QString& msg) {
    android_LogPriority prio = ANDROID_LOG_INFO;
    switch (type) {
    case QtDebugMsg:
        prio = ANDROID_LOG_DEBUG;
        break;
    case QtInfoMsg:
        prio = ANDROID_LOG_INFO;
        break;
    case QtWarningMsg:
        prio = ANDROID_LOG_WARN;
        break;
    case QtCriticalMsg:
    case QtFatalMsg:
        prio = ANDROID_LOG_ERROR;
        break;
    }
    const QByteArray utf8 = msg.toUtf8();
    __android_log_print(prio, "Qt", "%s", utf8.constData());
}

} // namespace

extern "C" JNIEXPORT void JNICALL Java_org_azaharvr_quest_AzaharVrActivity_nativeRun(
    JNIEnv* env, jclass, jobject activity, jstring j_native_lib_dir, jstring j_files_dir,
    jstring j_external_dir) {
    JavaVM* vm = nullptr;
    if (env->GetJavaVM(&vm) != JNI_OK || !vm) {
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "GetJavaVM failed");
        return;
    }
    jobject activity_ref = env->NewGlobalRef(activity);

    const std::string native_lib_dir = FromJString(env, j_native_lib_dir);
    const std::string files_dir = FromJString(env, j_files_dir);
    const std::string external_dir = FromJString(env, j_external_dir);

    __android_log_print(ANDROID_LOG_INFO, kLogTag,
                        "nativeRun: libs=%s files=%s external=%s", native_lib_dir.c_str(),
                        files_dir.c_str(), external_dir.c_str());

    // Configure Qt 6 offscreen QPA + font directory + SSL certs + user paths before QApplication.
    setenv("QT_QPA_PLATFORM", "offscreen", 1);
    setenv("QT_PLUGIN_PATH", native_lib_dir.c_str(), 1);
    const std::string font_dir = files_dir + "/fonts";
    setenv("QT_QPA_FONTDIR", font_dir.c_str(), 1);
    const std::string art_dir = files_dir + "/art";
    setenv("AZAHARFRAME_ART", art_dir.c_str(), 1);
    const std::string cert_file = files_dir + "/certs/cacert.pem";
    setenv("SSL_CERT_FILE", cert_file.c_str(), 1);

    const std::string config_dir = external_dir + "/config";
    const std::string data_dir = external_dir + "/data";
    const std::string cache_dir = files_dir + "/cache";
    setenv("HOME", external_dir.c_str(), 1);
    setenv("XDG_CONFIG_HOME", config_dir.c_str(), 1);
    setenv("XDG_DATA_HOME", data_dir.c_str(), 1);
    setenv("XDG_CACHE_HOME", cache_dir.c_str(), 1);
    // Archives are unpacked in the temporary folder (no /tmp here), by the 7-Zip packed as a library:
    // an app may only start programs from its library folder.
    mkdir(cache_dir.c_str(), 0700);
    const std::string temp_dir = cache_dir + "/tmp";
    mkdir(temp_dir.c_str(), 0700);
    setenv("TMPDIR", temp_dir.c_str(), 1);
    const std::string seven_zip = native_lib_dir + "/lib7zz.so";
    setenv("AZAHAR_7ZZ", seven_zip.c_str(), 1);

    qInstallMessageHandler(QtLogToLogcat);
    FileUtil::SetUserPath(external_dir + "/");
    // Packs the player copies there stay out of the headset's gallery.
    mkdir((external_dir + "/load").c_str(), 0770);
    if (std::FILE* marker = std::fopen((external_dir + "/load/.nomedia").c_str(), "a")) {
        std::fclose(marker);
    }
    const std::string texture_links = files_dir + "/textures";
    setenv("AZAHARVR_TEXTURE_LINKS", texture_links.c_str(), 1);
    CustomTex::Deletion::FinishDeletes(external_dir + "/load"); // what an earlier run had no time for
    Common::FrameTestSwitches::Load(); // before any thread reads a switch
    SetQuestAndroidContext(vm, activity_ref);

    std::string arg0 = "azahar";
    std::string arg1 = "--vr";
    std::vector<char*> argv{arg0.data(), arg1.data(), nullptr};
    const int rc = LaunchQtFrontend(2, argv.data());
    __android_log_print(ANDROID_LOG_INFO, kLogTag, "LaunchQtFrontend returned %d", rc);

    SetQuestAndroidContext(nullptr, nullptr);
    env->DeleteGlobalRef(activity_ref);
}

extern "C" JNIEXPORT void JNICALL
Java_org_azaharvr_quest_AzaharVrActivity_nativeRequestQuit(JNIEnv*, jclass) {
    __android_log_print(ANDROID_LOG_INFO, kLogTag, "nativeRequestQuit");
    if (QCoreApplication* app = QCoreApplication::instance()) {
        QMetaObject::invokeMethod(app, &QCoreApplication::quit, Qt::QueuedConnection);
    }
}

// The activity's mouse (AzaharVrActivity.java).
extern "C" JNIEXPORT void JNICALL Java_org_azaharvr_quest_AzaharVrActivity_nativeMouse(
    JNIEnv*, jclass, jfloat dx, jfloat dy, jfloat wheel, jint buttons) {
    namespace Feed = FrameXr::Input::MouseFeed;
    Feed::Move(dx, dy);
    Feed::Wheel(wheel);
    Feed::Buttons(static_cast<unsigned>(buttons));
}

extern "C" JNIEXPORT void JNICALL Java_org_azaharvr_quest_AzaharVrActivity_nativeMousePresent(
    JNIEnv* env, jclass, jboolean present, jstring j_name) {
    FrameXr::Input::MouseFeed::Present(present == JNI_TRUE,
                                       j_name ? FromJString(env, j_name) : std::string{});
}

#endif // __ANDROID__
