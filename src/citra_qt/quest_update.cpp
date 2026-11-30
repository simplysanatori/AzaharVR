// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#ifdef __ANDROID__

#include <jni.h>

#include <QCoreApplication>
#include <QProgressDialog>
#include <QTimer>

#include "citra_qt/quest_update.h"

namespace QuestUpdate {
namespace {

// UpdateInstaller.java's states past the percentage.
constexpr int kInstalling = 200, kNotDownloaded = -1;

/// The activity's methods. The GUI thread is a Java thread (AzaharQtMain), so it is attached.
class Methods {
public:
    Methods(void* vm, void* activity_) : activity(static_cast<jobject>(activity_)) {
        if (!vm || !activity ||
            static_cast<JavaVM*>(vm)->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) !=
                JNI_OK) {
            env = nullptr;
            return;
        }
        const jclass type = env->GetObjectClass(activity);
        start = env->GetMethodID(type, "startUpdate", "(Ljava/lang/String;)V");
        state = env->GetMethodID(type, "updateState", "()I");
        cancel = env->GetMethodID(type, "cancelUpdate", "()V");
        env->DeleteLocalRef(type);
        if (Failed() || !start || !state || !cancel) {
            env = nullptr;
        }
    }
    bool Ok() const {
        return env != nullptr;
    }
    bool Start(const std::string& url) {
        const jstring text = env->NewStringUTF(url.c_str());
        env->CallVoidMethod(activity, start, text);
        env->DeleteLocalRef(text);
        return !Failed();
    }
    int State() {
        const int s = env->CallIntMethod(activity, state);
        return Failed() ? kNotDownloaded : s;
    }
    void Cancel() {
        env->CallVoidMethod(activity, cancel);
        Failed();
    }

private:
    bool Failed() {
        if (!env->ExceptionCheck()) {
            return false;
        }
        env->ExceptionClear();
        return true;
    }
    JNIEnv* env = nullptr;
    jobject activity = nullptr;
    jmethodID start = nullptr, state = nullptr, cancel = nullptr;
};

} // namespace

Result Run(QWidget* parent, void* vm, void* activity, const std::string& url) {
    Methods java(vm, activity);
    if (url.empty() || !java.Ok() || !java.Start(url)) {
        return Result::NotDownloaded;
    }
    QProgressDialog box(QCoreApplication::translate("GMainWindow", "Downloading Update"),
                        QCoreApplication::translate("GMainWindow", "Cancel"), 0, 100, parent);
    box.setWindowTitle(QCoreApplication::translate("GMainWindow", "Update Available"));
    box.setWindowModality(Qt::WindowModal);
    box.setMinimumDuration(0);
    box.setAutoClose(false);
    box.setAutoReset(false);
    box.setValue(0);
    Result result = Result::Cancelled;
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, &box, [&] {
        const int s = java.State();
        if (s >= 0 && s <= 100) {
            box.setValue(s);
            return;
        }
        result = s == kInstalling      ? Result::Installing
                 : s == kNotDownloaded ? Result::NotDownloaded
                                       : Result::NotInstalled;
        box.accept();
    });
    timer.start(100);
    box.exec();
    timer.stop();
    if (result == Result::Cancelled) {
        java.Cancel();
    }
    return result;
}

} // namespace QuestUpdate

#endif // __ANDROID__
