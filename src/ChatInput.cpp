#include "ChatInput.h"
#include <QKeyEvent>

ChatInput::ChatInput(QWidget *parent) : QPlainTextEdit(parent) {
    setPlaceholderText(tr("Type a message... (Enter 发送 / Shift+Enter 换行)"));
    setFixedHeight(80);
    setTabChangesFocus(true);
}

void ChatInput::keyPressEvent(QKeyEvent *e) {
    const bool isEnter = (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter);
    if (isEnter) {
        const auto mod = e->modifiers();
        // Shift+Enter 或 Ctrl+Enter => 换行
        if (mod & (Qt::ShiftModifier | Qt::ControlModifier)) {
            QPlainTextEdit::keyPressEvent(e);
            return;
        }
        // 纯 Enter => 发送
        if (mod == Qt::NoModifier) {
            emit submitRequested();
            e->accept();
            return;
        }
    }
    QPlainTextEdit::keyPressEvent(e);
}
