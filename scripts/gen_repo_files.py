#!/usr/bin/env python3
"""生成 .gitignore / LICENSE / README.md（围栏用变量拼接，避免粘贴冲突）"""
import os, shutil, time
 
BT = '`' * 3
root = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
os.chdir(root)
 
GITIGNORE = """# --- 本地补丁备份（历史遗留，绝不提交）---
.bak_*/
.bak_repo_*/
*.bak
*.bak[0-9]*
*.bak[0-9][0-9]*
*.orig
*.rej
 
# --- 构建产物 ---
build/
build-*/
CMakeCache.txt
CMakeFiles/
cmake_install.cmake
Makefile
compile_commands.json
*.o
*.so
*.a
katool
katool_autogen/
 
# --- Qt / IDE ---
*.user
*.user.*
*.autosave
.qtcreator/
*.pro.user
moc_*.cpp
qrc_*.cpp
ui_*.h
 
# --- 本地数据 / 密钥（绝不提交）---
*.db
*.db-shm
*.db-wal
*.sqlite
*.sqlite3
*.key
*.pem
.env
.env.*
secrets.*
 
# --- 系统 / 编辑器 ---
.DS_Store
Thumbs.db
.vscode/
.idea/
*.swp
"""
 
LICENSE = """MIT License
 
Copyright (c) %s ZCYK124
 
Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:
 
The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.
 
THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
""" % time.strftime('%Y')
 
README = "\n".join([
    "# Katool",
    "",
    "基于 **Qt6** 构建的 AI Agent 桌面工具。多会话对话、工作区隔离、本地工具调用、流式推理。",
    "",
    "![C++17](https://img.shields.io/badge/C%2B%2B-17-blue)",
    "![Qt6](https://img.shields.io/badge/Qt-6-green)",
    "![License](https://img.shields.io/badge/license-MIT-brightgreen)",
    "",
    "## 功能",
    "",
    "- **多工作区 / 多会话**：左侧树形管理，每个会话独立上下文与系统提示",
    "- **流式输出**：SSE 增量渲染，推理模型单独显示思考状态与计时",
    "- **本地工具调用**：文件读写、命令执行，执行前需用户批准，支持连续工具轮次",
    "- **对话压缩**：长会话可摘要压缩，节省上下文窗口",
    "- **消息时间戳**：历史与实时消息均显示本地时间，可开关",
    "- **会话内查找**：Ctrl+F 查找，Ctrl+G 跳下一个",
    "- **每会话草稿**：切换会话自动保存 / 恢复输入内容",
    "- **导出**：当前会话导出为 TXT / HTML",
    "- **消息重试**：Ctrl+R 重新生成最后一条；右键任意用户消息可「编辑并重发」",
    "- **生成参数**：temperature / max_tokens / top_p 按 API 配置持久化",
    "- **上下文占用条**：状态栏实时估算 token 占比，70% 变黄、90% 变红",
    "- **模型快切**：状态栏下拉直接切换当前工作区的 API 配置",
    "- **密钥加密**：API Key 本地加密存储（OpenSSL AES-256-GCM），不入库明文",
    "",
    "## 构建",
    "",
    "依赖：",
    "",
    "| 组件 | 版本 |",
    "|---|---|",
    "| CMake | >= 3.16 |",
    "| 编译器 | 支持 C++17 |",
    "| Qt6 | Widgets / Network / Sql / Gui |",
    "| OpenSSL | 1.1 / 3.x |",
    "",
    BT + "bash",
    "cmake -B build -DCMAKE_BUILD_TYPE=Release",
    'cmake --build build -j"$(nproc)"',
    "./build/katool",
    BT,
    "",
    "Linux 上若 Qt6 不在标准路径，追加 -DCMAKE_PREFIX_PATH=/usr/lib/qt6。",
    "",
    "## 配置",
    "",
    "首次启动后进入 Settings -> API Keys... 新增配置：",
    "",
    "- **Base URL**：OpenAI 兼容端点，如 https://api.deepseek.com/v1",
    "- **Model**：如 deepseek-chat",
    "- **API Key**：仅本地加密保存到 ~/.local/share/katool/，不进源码、不进数据库明文",
    "",
    "生成参数在 Settings -> Generation Parameters... 中调整，留 -1 表示使用服务端默认。",
    "",
    "## 快捷键",
    "",
    "| 快捷键 | 动作 |",
    "|---|---|",
    "| Ctrl+Enter | 发送消息 |",
    "| Esc | 停止生成 / 中止工具 |",
    "| Ctrl+N | 新建工作区 |",
    "| Ctrl+Shift+N | 新建会话 |",
    "| Ctrl+R | 重新生成最后一条回复 |",
    "| Ctrl+F / Ctrl+G | 会话内查找 / 下一个 |",
    "| Ctrl+E | 压缩当前会话 |",
    "| Ctrl+L | 清空当前会话 |",
    "| Ctrl+, | API 设置 |",
    "",
    "## 项目结构",
    "",
    BT + "text",
    "src/",
    "   MainWindow.*       主窗口、菜单、会话与流式调度",
    "   ChatView.*         对话渲染、Markdown / 代码块、查找、右键",
    "   ChatInput.*        输入框（Ctrl+Enter 发送）",
    "   AiClient.*         SSE 流式请求、推理内容解析",
    "   Store.*            SQLite 存储（工作区 / 会话 / 消息 / 配置）",
    "   Crypto.*           AES-256-GCM 加解密",
    "   ToolRunner.*       本地命令执行",
    "   ToolProtocol.h     工具块协议解析",
    "   ChatRenderer.*     LaTeX 预处理等",
    BT,
    "",
    "## 许可证",
    "",
    "MIT，见 [LICENSE](LICENSE)。本项目动态链接 Qt6，使用时请遵守 Qt 的 **LGPL v3** 条款。",
    "",
    "## 作者",
    "",
    "**ZCYK124**",
    "",
])
 
FILES = {'.gitignore': GITIGNORE, 'LICENSE': LICENSE, 'README.md': README}
 
ts = time.strftime('%Y%m%d_%H%M%S')
bak = '.bak_repo_%s' % ts
existing = [f for f in FILES if os.path.exists(f)]
if existing:
    os.makedirs(bak, exist_ok=True)
    for f in existing:
        shutil.copy2(f, os.path.join(bak, f))
    print('已备份原有: %s -> %s/' % (', '.join(existing), bak))
 
for f, content in FILES.items():
    with open(f, 'w', encoding='utf-8') as fh:
        fh.write(content)
    print('写入 %-12s %6d 字节' % (f, len(content.encode('utf-8'))))
 
print('\nREADME 围栏检查: 独立围栏行数 = %d（应为 4：bash 开/闭、text 开/闭）'
      % sum(1 for ln in README.split('\n') if ln.strip() == BT))
