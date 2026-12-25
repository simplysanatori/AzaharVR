// Copyright 2026 AzaharVR contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

#include "citra_qt/frame_cover_logins.h"

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <QCoreApplication>
#include <QFormLayout>
#include <QInputDialog>
#include <QMessageBox>
#include <QPushButton>

#include "core/frame_online_http.h"
#include "core/mods/transfer.h"
#include "frame_xr/swkbd.h"

namespace Text = Common::CoverText;
using Core::Covers::LoginState;
using Core::Covers::SignInEnd;

namespace {

FrameCoverLogins* g_instance = nullptr;

QString Q(const char* text) {
    return QString::fromUtf8(text);
}

const char* Why(OnlineLibrary::ErrorCode code) {
    using OnlineLibrary::ErrorCode;
    switch (code) {
    case ErrorCode::NoConnection:
        return Text::kNoAnswer;
    case ErrorCode::Unauthorized:
    case ErrorCode::Forbidden:
        return Text::kNotAllowed;
    case ErrorCode::NotFound:
        return Text::kNotFound;
    case ErrorCode::RateLimited:
        return Text::kTooMany;
    case ErrorCode::Insecure:
        return Text::kNeedsHttps;
    case ErrorCode::InvalidInput:
        return Text::kNotAnAddress;
    default:
        return Text::kBadAnswer;
    }
}

/// Why it is no server's address, "" when it is one.
std::string ServerError(const std::string& typed) {
    const auto server = Core::Covers::CheckServer(typed);
    return server ? std::string{} : std::string(Why(server.error().code));
}

std::string KeyError(const std::string& typed) {
    return Core::Covers::CheckGridKey(typed) ? std::string{} : std::string(Text::kNotAKey);
}

} // namespace

struct FrameCoverLogins::SignIn {
    std::string server;
    bool in_menu = false;
    QPointer<QWidget> window;
    QPointer<QMessageBox> box; ///< the code in Azahar's window
    bool shown = false;        ///< the code in the menu
    std::atomic_bool flag{false};
    Mods::Transfer::Stopper stopper{flag};
    std::mutex mutex;
    std::condition_variable cv;
    std::thread thread;

    void Stop() {
        {
            std::scoped_lock lock{mutex};
            stopper.Stop();
        }
        cv.notify_all();
    }
    ~SignIn() {
        Stop();
        if (thread.joinable()) {
            thread.join();
        }
        if (box) {
            box->disconnect();
            box->deleteLater();
        }
    }
};

FrameCoverLogins::FrameCoverLogins(const std::string& dir, MenuHooks menu_)
    : logins{dir}, menu{std::move(menu_)} {
    g_instance = this;
    // From the covers' thread too: what a server said to a login
    logins.OnChange([this] {
        QMetaObject::invokeMethod(this, [this] { emit Changed(); }, Qt::QueuedConnection);
    });
}

FrameCoverLogins::~FrameCoverLogins() {
    sign_in.reset();
    logins.OnChange({});
    g_instance = nullptr;
}

FrameCoverLogins* FrameCoverLogins::Instance() {
    return g_instance;
}

LoginState FrameCoverLogins::RomM() const {
    return sign_in ? LoginState::Waiting : logins.RomMState();
}

LoginState FrameCoverLogins::GridKey() const {
    return logins.GridState();
}

void FrameCoverLogins::PressRomM(QWidget* window) {
    if (sign_in) { // no code yet
        CancelSignIn();
        return;
    }
    const LoginState state = logins.RomMState();
    if (state == LoginState::None) {
        AskServer(window);
        return;
    }
    MenuHooks::Dialog dialog;
    dialog.title = Q(Text::kRomM);
    dialog.body = QString::fromStdString(Core::Covers::ServerName(logins.RomM().server));
    dialog.confirm = Q(state == LoginState::NoToken ? Text::kSignIn : Text::kSignInAgain);
    dialog.cancel = Q(Text::kCancel);
    dialog.extra = Q(Text::kRemove);
    QPointer<QWidget> guard(window);
    Ask(window, dialog, [this, guard, in_menu = window == nullptr](int choice) {
        if (choice == 2) {
            if (!logins.SetRomM({}, {})) {
                menu.toast(Q(Text::kLoginNotSaved));
            }
        } else if (choice == 1 && (in_menu || guard)) {
            StartSignIn(guard);
        }
    });
}

void FrameCoverLogins::PressGridKey(QWidget* window) {
    if (logins.GridState() == LoginState::None) {
        AskKey(window);
        return;
    }
    MenuHooks::Dialog dialog;
    dialog.title = Q(Text::kRemoveKeyTitle);
    dialog.confirm = Q(Text::kRemove);
    dialog.cancel = Q(Text::kCancel);
    Ask(window, dialog, [this](int choice) {
        if (choice == 1 && !logins.SetGridKey({})) {
            menu.toast(Q(Text::kKeyNotSaved));
        }
    });
}

void FrameCoverLogins::Ask(QWidget* window, const MenuHooks::Dialog& dialog,
                           std::function<void(int)> answer) {
    if (window == nullptr) {
        menu.ask(dialog, std::move(answer));
        return;
    }
    QMessageBox box(window);
    box.setIcon(QMessageBox::NoIcon);
    box.setWindowTitle(dialog.title);
    box.setTextFormat(Qt::PlainText);
    box.setText(dialog.title);
    box.setInformativeText(dialog.body);
    const QPushButton* const confirm = box.addButton(dialog.confirm, QMessageBox::AcceptRole);
    const QPushButton* const extra =
        dialog.extra.isEmpty() ? nullptr
                               : box.addButton(dialog.extra, QMessageBox::DestructiveRole);
    QPushButton* const cancel = box.addButton(dialog.cancel, QMessageBox::RejectRole);
    box.setDefaultButton(cancel);
    box.setEscapeButton(cancel);
    box.exec();
    const QAbstractButton* const clicked = box.clickedButton();
    answer(clicked == confirm ? 1 : extra != nullptr && clicked == extra ? 2 : 0);
}

void FrameCoverLogins::Keyboard(const char* hint, const char* confirm, int max_length,
                                std::function<std::string(const std::string&)> check,
                                std::function<void(const std::string&)> done) {
    if (typing) {
        return;
    }
    FrameXr::Swkbd::Spec spec;
    spec.hint = hint;
    spec.max_length = max_length;
    spec.buttons = {{Text::kCancel, 0, false}, {confirm, 1, true}};
    spec.validate = std::move(check);
    spec.over_menu = true;
    QPointer<FrameCoverLogins> guard(this);
    typing = FrameXr::OpenGameKeyboard(
        std::move(spec), [guard, done = std::move(done)](const FrameXr::SwkbdOutcome& o) {
            QMetaObject::invokeMethod(
                qApp,
                [guard, done, o] {
                    if (!guard) {
                        return;
                    }
                    guard->typing = false;
                    if (o.shown && o.button == 1) {
                        done(o.text);
                    }
                },
                Qt::QueuedConnection);
        });
}

void FrameCoverLogins::AskServer(QWidget* window) {
    if (window == nullptr) {
        Keyboard(Text::kRomMAddress, Text::kSignIn, 500, ServerError,
                 [this](const std::string& text) { UseServer(text, nullptr); });
        return;
    }
    QPointer<QWidget> guard(window);
    QString text;
    for (;;) {
        bool ok = false;
        text = QInputDialog::getText(window, Q(Text::kRomM), Q(Text::kRomMAddress),
                                     QLineEdit::Normal, text, &ok);
        if (!ok || !guard) {
            return;
        }
        const std::string why = ServerError(text.toStdString());
        if (why.empty()) {
            UseServer(text.toStdString(), window);
            return;
        }
        QMessageBox::warning(window, Q(Text::kRomM), QString::fromStdString(why));
        if (!guard) {
            return;
        }
    }
}

void FrameCoverLogins::AskKey(QWidget* window) {
    if (window == nullptr) {
        Keyboard(Text::kGridKey, Text::kSave, 256, KeyError,
                 [this](const std::string& text) { UseKey(text); });
        return;
    }
    QPointer<QWidget> guard(window);
    for (;;) {
        bool ok = false;
        const QString text = QInputDialog::getText(window, Q(Text::kGridKey), Q(Text::kGridKey),
                                                   QLineEdit::Password, {}, &ok)
                                 .trimmed();
        if (!ok || !guard) {
            return;
        }
        const std::string why = KeyError(text.toStdString());
        if (why.empty()) {
            UseKey(text.toStdString());
            return;
        }
        QMessageBox::warning(window, Q(Text::kGridKey), QString::fromStdString(why));
        if (!guard) {
            return;
        }
    }
}

void FrameCoverLogins::UseKey(const std::string& typed) {
    menu.toast(Q(logins.SetGridKey(typed) ? Text::kKeySaved : Text::kKeyNotSaved));
}

void FrameCoverLogins::UseServer(const std::string& typed, QWidget* window) {
    const auto server = Core::Covers::CheckServer(typed);
    if (!server || !logins.SetRomM(server.value(), {})) {
        menu.toast(Q(server ? Text::kLoginNotSaved : Why(server.error().code)));
        return;
    }
    StartSignIn(window);
}

void FrameCoverLogins::StartSignIn(QWidget* window) {
    if (sign_in) {
        return;
    }
    const Core::Covers::RomMLogin login = logins.RomM();
    if (login.server.empty()) {
        return;
    }
    sign_in = std::make_unique<SignIn>();
    sign_in->server = login.server;
    sign_in->in_menu = window == nullptr;
    sign_in->window = window;
    SignIn* const run = sign_in.get(); // it joins the thread before it goes
    run->thread = std::thread([this, run, login, number = ++sign_ins] {
        Core::Covers::SignInIo io;
        io.http = Core::Online::MakeHttp({.stopper = &run->stopper});
        io.wait = [run](std::chrono::seconds time) {
            std::unique_lock lock{run->mutex};
            return !run->cv.wait_for(lock, time, [run] { return run->stopper.Stopped(); });
        };
        const auto post = [this, number](auto what) { // not to another try, nor after its end
            QMetaObject::invokeMethod(
                this,
                [this, number, what = std::move(what)] {
                    if (sign_in && sign_ins == number) {
                        what();
                    }
                },
                Qt::QueuedConnection);
        };
        io.show = [this, &post](const std::string& address, const std::string& code) {
            post([this, address = QString::fromStdString(address),
                  code = QString::fromStdString(code)] { ShowCode(address, code); });
        };
        const auto result = Core::Covers::SignInToRomM(login.server, login.device, io);
        post([this, result] { EndSignIn(result); });
    });
    emit Changed();
}

void FrameCoverLogins::ShowCode(const QString& address, const QString& code) {
    if (sign_in->in_menu) {
        if (!menu.open()) { // closed meanwhile
            CancelSignIn();
            return;
        }
        sign_in->shown = true;
        MenuHooks::Dialog dialog;
        dialog.title = Q(Text::kSignInTitle);
        dialog.body = Q(Text::kSignInBody) + QLatin1Char('\n') + address;
        dialog.rows = {{Text::kCode, code.toStdString()}};
        dialog.confirm = Q(Text::kCancel);
        menu.ask(dialog, [this](int) {
            if (sign_in) {
                sign_in->shown = false;
            }
            CancelSignIn();
        });
        return;
    }
    if (!sign_in->window) { // the window is gone
        CancelSignIn();
        return;
    }
    auto* const box = new QMessageBox(sign_in->window);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setIcon(QMessageBox::NoIcon);
    box->setWindowTitle(Q(Text::kSignInTitle));
    box->setTextFormat(Qt::PlainText);
    box->setText(Q(Text::kSignInBody));
    box->setInformativeText(address + QLatin1Char('\n') + code);
    box->setTextInteractionFlags(Qt::TextSelectableByMouse);
    box->addButton(Q(Text::kCancel), QMessageBox::RejectRole);
    connect(box, &QDialog::finished, this, [this] { CancelSignIn(); });
    sign_in->box = box;
    box->open();
}

void FrameCoverLogins::EndSignIn(const Core::Covers::SignInResult& result) {
    const std::string server = sign_in->server;
    if (sign_in->shown) {
        menu.close();
    }
    sign_in.reset();
    const char* text = nullptr;
    switch (result.end) {
    case SignInEnd::SignedIn:
        if (logins.SetRomM(server, result.token)) {
            logins.AnswerRomM(logins.RomMSerial(), true); // it was tried just now
            text = Text::kSignedIn;
        } else {
            text = Text::kLoginNotSaved;
        }
        break;
    case SignInEnd::Denied:
        text = Text::kSignInRefused;
        break;
    case SignInEnd::Expired:
        text = Text::kCodeRanOut;
        break;
    case SignInEnd::Failed:
        text = Why(result.error);
        break;
    case SignInEnd::Cancelled:
        break;
    }
    if (text != nullptr) {
        menu.toast(Q(text));
    }
    emit Changed();
}

void FrameCoverLogins::CancelSignIn() {
    if (!sign_in) {
        return;
    }
    sign_in.reset();
    emit Changed();
}

QWidget* MakeCoverLoginRows(QWidget* parent) {
    FrameCoverLogins* const logins = FrameCoverLogins::Instance();
    if (logins == nullptr) {
        return nullptr;
    }
    auto* const rows = new QWidget(parent);
    auto* const form = new QFormLayout(rows);
    form->setContentsMargins(0, 0, 0, 0);
    auto* const romm = new QPushButton(rows);
    auto* const key = new QPushButton(rows);
    romm->setToolTip(Q(Text::kRomMTip));
    key->setToolTip(Q(Text::kGridKeyTip));
    romm->setAutoDefault(false);
    key->setAutoDefault(false);
    form->addRow(Q(Text::kRomM), romm);
    form->addRow(Q(Text::kGridKey), key);
    const auto update = [logins, romm, key] {
        romm->setText(Q(Text::RomMValue(logins->RomM())));
        key->setText(Q(Text::GridKeyValue(logins->GridKey())));
    };
    update();
    QObject::connect(logins, &FrameCoverLogins::Changed, rows, update);
    QObject::connect(romm, &QPushButton::clicked, logins,
                     [logins, rows] { logins->PressRomM(rows->window()); });
    QObject::connect(key, &QPushButton::clicked, logins,
                     [logins, rows] { logins->PressGridKey(rows->window()); });
    return rows;
}
