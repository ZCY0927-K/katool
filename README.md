# Katool

基于 **Qt6** 构建的 AI Agent 桌面工具。多会话对话、工作区隔离、本地工具调用、流式推理。

![C++17](https://img.shields.io/badge/C%2B%2B-17-blue)
![Qt6](https://img.shields.io/badge/Qt-6-green)
![License](https://img.shields.io/badge/license-MIT-brightgreen)

## 功能

- **多工作区 / 多会话**：左侧树形管理，每个会话独立上下文与系统提示
- **流式输出**：SSE 增量渲染，推理模型单独显示思考状态与计时
- **本地工具调用**：文件读写、命令执行，执行前需用户批准，支持连续工具轮次
- **对话压缩**：长会话可摘要压缩，节省上下文窗口
- **消息时间戳**：历史与实时消息均显示本地时间，可开关
- **会话内查找**：Ctrl+F 查找，Ctrl+G 跳下一个
- **每会话草稿**：切换会话自动保存 / 恢复输入内容
- **导出**：当前会话导出为 TXT / HTML
- **消息重试**：Ctrl+R 重新生成最后一条；右键任意用户消息可「编辑并重发」
- **生成参数**：temperature / max_tokens / top_p 按 API 配置持久化
- **上下文占用条**：状态栏实时估算 token 占比，70% 变黄、90% 变红
- **模型快切**：状态栏下拉直接切换当前工作区的 API 配置
- **密钥加密**：API Key 本地加密存储（OpenSSL AES-256-GCM），不入库明文

## 构建

依赖：

| 组件 | 版本 |
|---|---|
| CMake | >= 3.16 |
| 编译器 | 支持 C++17 |
| Qt6 | Widgets / Network / Sql / Gui |
| OpenSSL | 1.1 / 3.x |

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
./build/katool
```

Linux 上若 Qt6 不在标准路径，追加 -DCMAKE_PREFIX_PATH=/usr/lib/qt6。

## 配置

首次启动后进入 Settings -> API Keys... 新增配置：

- **Base URL**：OpenAI 兼容端点，如 https://api.deepseek.com/v1
- **Model**：如 deepseek-chat
- **API Key**：仅本地加密保存到 ~/.local/share/katool/，不进源码、不进数据库明文

生成参数在 Settings -> Generation Parameters... 中调整，留 -1 表示使用服务端默认。

## 快捷键

| 快捷键 | 动作 |
|---|---|
| Ctrl+Enter | 发送消息 |
| Esc | 停止生成 / 中止工具 |
| Ctrl+N | 新建工作区 |
| Ctrl+Shift+N | 新建会话 |
| Ctrl+R | 重新生成最后一条回复 |
| Ctrl+F / Ctrl+G | 会话内查找 / 下一个 |
| Ctrl+E | 压缩当前会话 |
| Ctrl+L | 清空当前会话 |
| Ctrl+, | API 设置 |

## 项目结构

```text
src/
   MainWindow.*       主窗口、菜单、会话与流式调度
   ChatView.*         对话渲染、Markdown / 代码块、查找、右键
   ChatInput.*        输入框（Ctrl+Enter 发送）
   AiClient.*         SSE 流式请求、推理内容解析
   Store.*            SQLite 存储（工作区 / 会话 / 消息 / 配置）
   Crypto.*           AES-256-GCM 加解密
   ToolRunner.*       本地命令执行
   ToolProtocol.h     工具块协议解析
   ChatRenderer.*     LaTeX 预处理等
```

## 许可证

MIT，见 [LICENSE](LICENSE)。本项目动态链接 Qt6，使用时请遵守 Qt 的 **LGPL v3** 条款。

## 作者

**ZCYK124**
