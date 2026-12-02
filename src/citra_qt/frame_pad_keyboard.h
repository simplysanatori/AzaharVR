// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#pragma once

// AzaharFrame qtfit: typing with a gamepad. A pressed on a text field (FramePadNav) opens this
// key grid over the window: the D-pad moves between the keys, A types one, OK puts the text in
// the field, B leaves it as it was. The Artic Base address, Direct Connect's, a room's name.

#include <vector>
#include <QDialog>

class QLineEdit;
class QPushButton;

class FramePadKeyboard : public QDialog {
    Q_OBJECT

public:
    /// Opens over `field`'s window (modal, no event loop of its own) and, on OK, sets its text.
    static void Edit(QLineEdit* field);

private:
    explicit FramePadKeyboard(QLineEdit* field);

    void Type(const QString& key);
    void SetShift(bool on);

    QLineEdit* text = nullptr;
    QPushButton* shift = nullptr;
    std::vector<QPushButton*> letters;
    bool shifted = false;
};
