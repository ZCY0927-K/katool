#pragma once
#include <QDialog>

class QRadioButton;
class QSpinBox;
class QLabel;
class QPushButton;

// 粗略 token 估算（中文 ~1.5/字，其他 ~0.3/字）
inline int estimateTokens(const QString &s) {
    int cjk = 0, other = 0;
    for (QChar ch : s) {
        ushort u = ch.unicode();
        if ((u >= 0x4E00 && u <= 0x9FFF) || (u >= 0x3400 && u <= 0x4DBF))
            cjk++;
        else
            other++;
    }
    return int(cjk * 1.5 + other * 0.3);
}

class CompressDialog : public QDialog {
    Q_OBJECT
public:
    enum Mode { AiSummary, Truncate };

    // totalMsgs: 当前工作区消息总数；canAi: 是否有可用 profile
    CompressDialog(int totalMsgs, int totalTokens,
                   bool canAi, QWidget *parent = nullptr);

    Mode mode() const;
    int  keepRecent() const;

private slots:
    void updatePreview();

private:
    QRadioButton *m_radioAi   = nullptr;
    QRadioButton *m_radioTrunc= nullptr;
    QSpinBox     *m_keep      = nullptr;
    QLabel       *m_preview   = nullptr;
    QPushButton  *m_okBtn     = nullptr;
    int           m_totalMsgs = 0;
    int           m_totalTokens = 0;
};
