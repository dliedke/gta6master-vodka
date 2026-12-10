# GTAVI Master for vodka

[English](README.md) | 简体中文

适用于 Windows x64 的 GTA VI 单机修改器，配合 [vodka](https://github.com/skuza-oss/vodka)（larp）和 [VIctory](https://github.com/Marvisak/VIctory) runner 使用，目标游戏版本为 Scarlett `1.0.2.1`。本项目 fork 自 [oakboat/gta6master](https://github.com/oakboat/gta6master)，并针对 vodka 做了适配。

## 快速开始

1. 启动 `vodka.exe` 并进入单机剧情。
2. 运行 `gta6master.exe`，`gta6master.dll` 和 `gta6master-cli.exe` 需放在同一目录。
3. 修改器会自动注入 `vodka.exe`。如需手动选择窗口，取消勾选 **自动注入 vodka.exe**，选中窗口后点 **注入 DLL**。
4. 在游戏中按 **Insert** 或 **Home** 打开菜单，**Esc** 关闭。
5. 不关闭游戏而移除修改器：点 **卸载 DLL**，或直接关闭 `gta6master.exe`。关闭加载器会从它注入过的所有游戏中卸载修改器。

请注入 `vodka.exe`，不要注入 `vodka-launcher.exe`。菜单打开时，游戏不会读取键盘和鼠标输入。

发行包附带的 [使用说明](使用说明.txt) 包含更详细的操作步骤和常见问题。

## 本 fork 的新功能

- **收藏。** 点击选项旁的 ☆ 星标即可加入收藏。至少收藏一项后会出现 **收藏** 页。
- **启动时开启收藏。** 在 **收藏** 页勾选 **修改器启动时自动开启收藏的选项**。游戏就绪后，收藏的选项会依次开启。
- **自动注入。** 加载器发现 `vodka.exe` 后会自动注入，会先等待游戏运行约 15 秒。手动卸载后，不会再次注入同一个游戏窗口。
- **关闭即卸载。** 关闭 `gta6master.exe` 会从它注入过的游戏中卸载修改器。
- **修改器图标。** 程序使用带红色 “T” 角标的 GTA VI 图标。
- 菜单快捷键避开了 vodka 的 F5–F10：**Insert**/**Home** 打开菜单，**End** 传送到标点，可在 **设置** 页修改。
- 生命区域新增 **上帝模式** 复选框，**武器** 页新增 **所有武器无限弹药**。

## 功能

| 页面 | 主要功能 |
| --- | --- |
| 玩家 | 上帝模式、生命与护甲、无限体力、通缉等级与永不通缉、穿墙、快速奔跑、隐身、禁止倒地、射线命中秒杀、传送到射线命中点 |
| 属性 | 角色属性等级、犯罪记录、关系和现金 |
| 载具 | 从 329 种车型中刷车、维修与自动维修、加速、氮气、防弹轮胎、无限燃油、车门、车灯、配件、速度表悬浮窗 |
| 武器 | 获取和装备武器、武器组合、补充弹药和无限弹药 |
| 地图 | 标点传送与自动传送、保存位置、坐标传送、撤销传送 |
| 世界 | 时间和天气控制、慢动作、交通和行人密度、停电效果、周边区域操作 |
| 脚本 | 你自己的 Lua 页面和自动化脚本 |
| 设置 | 语言、菜单快捷键和标点传送键 |

界面支持英文和简体中文，可在加载器的 **语言** 菜单中选择。语言、收藏和设置会保存到当前 Windows 用户。

## Lua 脚本

将 `.lua` 文件放入 `%LOCALAPPDATA%\gta6master\scripts`，然后在 **脚本** 页点 **重新加载脚本**。脚本可以添加页面、开关修改器选项、调用游戏 Native 和读写内存。详见 [Lua 脚本参考](docs/lua-scripting.zh-CN.md) 和 [示例](examples/)。

## 命令行

```powershell
.\gta6master-cli.exe list
.\gta6master-cli.exe attach <PID>
.\gta6master-cli.exe detach <PID>
```

## 常见问题

- 日志位于 `%LOCALAPPDATA%\gta6master\logs\gta6master-<PID>.log`，**日志** 页会显示最新消息。
- 如果选项一直是灰色，说明游戏仍在加载，请稍候。注入后修改器会在几分钟内持续重试。
- 许多功能尚未在游戏中完整测试，如遇问题欢迎反馈。

## 构建

需要安装带 C++ 桌面开发工作负载的 Visual Studio，以及 CMake 3.24 或更高版本。

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

程序输出到 `build\bin\Release`。每次推送到 `main` 时，GitHub Actions 也会构建 Release ZIP。

## 致谢

- **[oakboat/gta6master](https://github.com/oakboat/gta6master)**（oakboat 及贡献者）是原版修改器，这里几乎所有内容都来自该项目。请为原项目点星支持。
- **[vodka](https://github.com/skuza-oss/vodka)** 和 **[VIctory](https://github.com/Marvisak/VIctory)** 是修改器配合使用的 runner。
- **[Dear ImGui](https://github.com/ocornut/imgui)**、**[MinHook](https://github.com/TsudaKageyu/minhook)** 和 **[Lua](https://www.lua.org/)** 按各自许可证使用，许可证随发行 ZIP 一同提供。
