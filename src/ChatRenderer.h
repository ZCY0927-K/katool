#pragma once
#include <QString>

namespace ChatRenderer {
    // 预处理：把 $...$ 和 $$...$$ 里的 LaTeX 替换为 Unicode 近似
    QString preprocessLatex(const QString &md);
}
