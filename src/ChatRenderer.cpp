#include "ChatRenderer.h"
#include <QHash>
#include <QRegularExpression>

namespace ChatRenderer {

static QString latexToUnicode(const QString &latex) {
    // 命令 → Unicode 符号
    static const QHash<QString, QString> greek = {
        {"\\alpha","α"}, {"\\beta","β"}, {"\\gamma","γ"}, {"\\delta","δ"},
        {"\\epsilon","ε"}, {"\\zeta","ζ"}, {"\\eta","η"}, {"\\theta","θ"},
        {"\\iota","ι"}, {"\\kappa","κ"}, {"\\lambda","λ"}, {"\\mu","μ"},
        {"\\nu","ν"}, {"\\xi","ξ"}, {"\\pi","π"}, {"\\rho","ρ"},
        {"\\sigma","σ"}, {"\\tau","τ"}, {"\\phi","φ"}, {"\\chi","χ"},
        {"\\psi","ψ"}, {"\\omega","ω"},
        {"\\Gamma","Γ"}, {"\\Delta","Δ"}, {"\\Theta","Θ"}, {"\\Lambda","Λ"},
        {"\\Pi","Π"}, {"\\Sigma","Σ"}, {"\\Phi","Φ"}, {"\\Psi","Ψ"},
        {"\\Omega","Ω"},
        {"\\sum","∑"}, {"\\prod","∏"}, {"\\int","∫"}, {"\\oint","∮"},
        {"\\infty","∞"}, {"\\partial","∂"}, {"\\nabla","∇"},
        {"\\pm","±"}, {"\\mp","∓"}, {"\\times","×"}, {"\\div","÷"},
        {"\\cdot","·"}, {"\\cdots","⋯"},
        {"\\leq","≤"}, {"\\geq","≥"}, {"\\neq","≠"}, {"\\approx","≈"},
        {"\\equiv","≡"}, {"\\propto","∝"},
        {"\\rightarrow","→"}, {"\\leftarrow","←"}, {"\\Rightarrow","⇒"},
        {"\\Leftarrow","⇐"}, {"\\leftrightarrow","↔"},
        {"\\in","∈"}, {"\\notin","∉"}, {"\\subset","⊂"}, {"\\supset","⊃"},
        {"\\cup","∪"}, {"\\cap","∩"}, {"\\emptyset","∅"}, {"\\forall","∀"},
        {"\\exists","∃"},
        {"\\sqrt","√"}, {"\\angle","∠"}, {"\\degree","°"},
        {"\\sin","sin"}, {"\\cos","cos"}, {"\\tan","tan"},
        {"\\log","log"}, {"\\ln","ln"}, {"\\exp","exp"},
    };

    // 上标映射（全部显式 QChar 码点，避免多字节字面量问题）
    static const QHash<QChar, QChar> sup = {
        {QChar(0x0030), QChar(0x2070)},  // 0 → ⁰
        {QChar(0x0031), QChar(0x00B9)},  // 1 → ¹
        {QChar(0x0032), QChar(0x00B2)},  // 2 → ²
        {QChar(0x0033), QChar(0x00B3)},  // 3 → ³
        {QChar(0x0034), QChar(0x2074)},  // 4 → ⁴
        {QChar(0x0035), QChar(0x2075)},  // 5 → ⁵
        {QChar(0x0036), QChar(0x2076)},  // 6 → ⁶
        {QChar(0x0037), QChar(0x2077)},  // 7 → ⁷
        {QChar(0x0038), QChar(0x2078)},  // 8 → ⁸
        {QChar(0x0039), QChar(0x2079)},  // 9 → ⁹
        {QChar(0x006E), QChar(0x207F)},  // n → ⁿ
        {QChar(0x0069), QChar(0x2071)},  // i → ⁱ
        {QChar(0x0078), QChar(0x02E3)},  // x → ˣ
        {QChar(0x002B), QChar(0x207A)},  // + → ⁺
        {QChar(0x002D), QChar(0x207B)},  // - → ⁻
        {QChar(0x0061), QChar(0x1D43)},  // a → ᵃ
        {QChar(0x0062), QChar(0x1D47)},  // b → ᵇ
        {QChar(0x0063), QChar(0x1D9C)},  // c → ᶜ
        {QChar(0x0064), QChar(0x1D48)},  // d → ᵈ
        {QChar(0x0065), QChar(0x1D49)},  // e → ᵉ
    };

    // 下标映射
    static const QHash<QChar, QChar> sub = {
        {QChar(0x0030), QChar(0x2080)},  // 0 → ₀
        {QChar(0x0031), QChar(0x2081)},  // 1 → ₁
        {QChar(0x0032), QChar(0x2082)},  // 2 → ₂
        {QChar(0x0033), QChar(0x2083)},  // 3 → ₃
        {QChar(0x0034), QChar(0x2084)},  // 4 → ₄
        {QChar(0x0035), QChar(0x2085)},  // 5 → ₅
        {QChar(0x0036), QChar(0x2086)},  // 6 → ₆
        {QChar(0x0037), QChar(0x2087)},  // 7 → ₇
        {QChar(0x0038), QChar(0x2088)},  // 8 → ₈
        {QChar(0x0039), QChar(0x2089)},  // 9 → ₉
        {QChar(0x0061), QChar(0x2090)},  // a → ₐ
        {QChar(0x0065), QChar(0x2091)},  // e → ₑ
        {QChar(0x0069), QChar(0x1D62)},  // i → ᵢ
        {QChar(0x006A), QChar(0x2C7C)},  // j → ⱼ
        {QChar(0x006B), QChar(0x2096)},  // k → ₖ
        {QChar(0x006C), QChar(0x2097)},  // l → ₗ
        {QChar(0x006D), QChar(0x2098)},  // m → ₘ
        {QChar(0x006E), QChar(0x2099)},  // n → ₙ
        {QChar(0x006F), QChar(0x2092)},  // o → ₒ
        {QChar(0x0070), QChar(0x209A)},  // p → ₚ
        {QChar(0x0072), QChar(0x1D63)},  // r → ᵣ
        {QChar(0x0073), QChar(0x209B)},  // s → ₛ
        {QChar(0x0074), QChar(0x209C)},  // t → ₜ
        {QChar(0x0075), QChar(0x1D64)},  // u → ᵤ
        {QChar(0x0076), QChar(0x1D65)},  // v → ᵥ
        {QChar(0x0078), QChar(0x2093)},  // x → ₓ
    };

    QString r = latex;
    // 1. 命令替换（\xxx）
    // 单次正则扫描 + 查表（原来是 80 次全串 replace）
    {
        static const QRegularExpression cmdRe(QStringLiteral("\\\\[a-zA-Z]+"));
        QString out;
        out.reserve(r.size());
        int pos = 0;
        auto it = cmdRe.globalMatch(r);
        while (it.hasNext()) {
            const auto m = it.next();
            out.append(r.mid(pos, m.capturedStart() - pos));
            const auto hit = greek.constFind(m.captured(0));
            out.append(hit == greek.constEnd() ? m.captured(0) : hit.value());
            pos = m.capturedEnd();
        }
        out.append(r.mid(pos));
        r = out;
    }

    // 2. 上标 x^{2} / x^2
    if (r.contains(QLatin1Char('^'))) {
        QRegularExpression supRe(QStringLiteral("\\^\\{([^{}]+)\\}|\\^([^\\s])"));
        QString out;
        out.reserve(r.size());
        int pos = 0;
        auto it = supRe.globalMatch(r);
        while (it.hasNext()) {
            auto m = it.next();
            out.append(r.mid(pos, m.capturedStart() - pos));
            const QString grp = m.captured(1).isEmpty() ? m.captured(2) : m.captured(1);
            QString rep;
            bool ok = true;
            for (QChar c : grp) {
                if (sup.contains(c)) rep.append(sup.value(c));
                else { ok = false; break; }
            }
            if (ok && !rep.isEmpty()) out.append(rep);
            else out.append(m.captured(0));
            pos = m.capturedEnd();
        }
        out.append(r.mid(pos));
        r = out;
    }

    // 3. 下标 x_{i} / x_i
    if (r.contains(QLatin1Char('_'))) {
        QRegularExpression subRe(QStringLiteral("_\\{([^{}]+)\\}|_([^\\s])"));
        QString out;
        out.reserve(r.size());
        int pos = 0;
        auto it = subRe.globalMatch(r);
        while (it.hasNext()) {
            auto m = it.next();
            out.append(r.mid(pos, m.capturedStart() - pos));
            const QString grp = m.captured(1).isEmpty() ? m.captured(2) : m.captured(1);
            QString rep;
            bool ok = true;
            for (QChar c : grp) {
                if (sub.contains(c)) rep.append(sub.value(c));
                else { ok = false; break; }
            }
            if (ok && !rep.isEmpty()) out.append(rep);
            else out.append(m.captured(0));
            pos = m.capturedEnd();
        }
        out.append(r.mid(pos));
        r = out;
    }

    // 4. 去掉剩余未识别的 \command
    if (r.contains(QLatin1Char('\\')))
        r.remove(QRegularExpression(QStringLiteral("\\\\[a-zA-Z]+")));
    return r;
}

QString preprocessLatex(const QString &md) {
    // 快速路径：不含 $ 也不含反斜杠 => 不可能有 LaTeX，直接返回
    if (md.isEmpty()
        || (!md.contains(QLatin1Char('$')) && !md.contains(QLatin1Char('\\'))))
        return md;
 
    QString s = md;

    // 块公式 $$...$$ → 空行 + 内容 + 空行
    {
        QRegularExpression blockRe(QStringLiteral("\\$\\$([\\s\\S]+?)\\$\\$"));
        QString out;
        out.reserve(s.size());
        int pos = 0;
        auto it = blockRe.globalMatch(s);
        while (it.hasNext()) {
            auto m = it.next();
            out.append(s.mid(pos, m.capturedStart() - pos));
            const QString inner = latexToUnicode(m.captured(1).trimmed());
            out.append(QStringLiteral("\n") + inner + QStringLiteral("\n"));
            pos = m.capturedEnd();
        }
        out.append(s.mid(pos));
        s = out;
    }

    // 行内公式 $...$
    {
        QRegularExpression inlineRe(QStringLiteral("\\$([^$\\n]+?)\\$"));
        QString out;
        out.reserve(s.size());
        int pos = 0;
        auto it = inlineRe.globalMatch(s);
        while (it.hasNext()) {
            auto m = it.next();
            out.append(s.mid(pos, m.capturedStart() - pos));
            out.append(latexToUnicode(m.captured(1)));
            pos = m.capturedEnd();
        }
        out.append(s.mid(pos));
        s = out;
    }
    return s;
}

} // namespace ChatRenderer
