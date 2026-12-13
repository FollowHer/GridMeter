# GridMeter 2.6

GridMeter 是一个面向 **Aim Lab Gridshot 本地训练**的 Windows x64 屏幕识别与输入时序实验。它用 DXGI 采集画面，通过 Direct3D 11 对画面降采样，再识别目标并记录输入间隔。仓库包含 C++ 源码、HLSL 着色器和验证工具。

> 仅在明确允许自动化的离线或本地环境中使用。程序不能判断一轮训练是否会联网计分，请勿将自动化成绩提交到公开榜单。同色界面或特效也可能被误识别。

## 构建

需要 Windows x64、Visual Studio 的「使用 C++ 的桌面开发」工具和 Windows SDK（包含 `fxc.exe`）。

在 **x64 Native Tools Command Prompt for Visual Studio** 中进入仓库目录，运行：

```bat
build.cmd
```

构建成功后生成 `GridMeter.exe`。请优先使用开发者命令提示符：从普通终端启动时，脚本会尝试一个固定的 Visual Studio 安装路径，其他电脑上不一定存在。

## 操作与验证

- **F8**：在允许自动化的本地训练中按住启用，松开即停。切换前台窗口也会停止。
- **F9 / Esc**：急停。单轮最多运行 65 秒。
- **F6**：训练结束后切回面板，查看最近 5 条本机 Gridshot 记录。只读本机档案，不联网、不写入游戏数据库。

2.6 版的程序点击上限为平均 **8.1 次/秒**，不限制手动输入，也不等于实际命中率。窗口统计口径见[使用说明](使用说明.txt)。

| 验证项目 | 命令 |
| --- | --- |
| 编译限速检查并复核计时，不发送鼠标输入 | `build.cmd limits`，再运行 `limitcheck.exe clock` |
| 编译并运行图像识别与控制器单元测试 | `build.cmd test`，再运行 `test.exe` |

已有的限速结果见 [limits.txt](limits.txt)。识别单元测试不包含最终的 8.1 次/秒限速，不能用它预测实战得分。

## 署名

- 项目维护：**FollowHer**
- README 撰稿：**dot（AI 助手）**、**ChatGPT 6.3 Astra**
