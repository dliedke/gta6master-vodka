# GTA VI Trainer

[English](../README.md) | **简体中文** | [Deutsch](README.de.md) | [Français](README.fr.md) | [Español](README.es.md) | [Italiano](README.it.md) | [Português (Brasil)](README.pt-BR.md) | [Nederlands](README.nl.md) | [日本語](README.ja.md) | [العربية](README.ar.md)

适用于 Windows x64 的 GTA VI 单机修改器。本项目 fork 自 [oakboat/gta6master](https://github.com/oakboat/gta6master)，并做了改进。

<p align="center">
  <a href="https://www.buymeacoffee.com/dliedke" target="_blank" rel="noopener noreferrer"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png" alt="Buy Me a Coffee" height="45"></a>
</p>

<p align="center">☕ 如果这个修改器让你的游戏更有趣，欢迎请我喝杯咖啡，这能让更新持续下去。非常感谢你的支持！❤️</p>

<table align="center">
  <tr>
    <td align="center" width="50%"><img src="images/menu-favorites.png" alt="收藏"><br><em>收藏页：载具和选项集中在一处</em></td>
    <td align="center" width="50%"><img src="images/menu-vehicle.png" alt="载具"><br><em>载具页：从 329 种车型中刷车</em></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="images/snow-night.jpg" alt="夜间下雪"><br><em>夜间下雪（世界页）</em></td>
    <td align="center" width="50%"><img src="images/snow-day.jpg" alt="白天下雪"><br><em>白天下雪（世界页）</em></td>
  </tr>
  <tr>
    <td align="center" colspan="2"><img src="images/snow-tracks.jpg" alt="雪地上的轮胎印" width="50%"><br><em>雪地上的轮胎印（世界页）</em></td>
  </tr>
</table>

## 快速开始

1. 启动游戏并进入单机剧情。
2. 运行 `gta6trainer.exe`，`gta6trainer.dll` 和 `gta6trainer-cli.exe` 需放在同一目录。
3. 修改器会自动注入游戏。如需手动选择窗口，在 **选项** 菜单中关闭自动注入，选中窗口后点 **注入 DLL**。
4. 在游戏中按 **Insert** 或 **Home** 打开菜单，按 **Esc** 或点 **X** 关闭。
5. 不关闭游戏而移除修改器：点 **卸载 DLL**，或直接关闭 `gta6trainer.exe`。关闭加载器会从它注入过的所有游戏中卸载修改器。

请注入游戏本身，不要注入启动器。菜单打开时，游戏不会读取键盘和鼠标输入。也支持 Tequila 的实验性原生模式，但该模式下无法使用**下雪**。

发行包附带的 [使用说明](../使用说明.txt) 包含更详细的操作步骤和常见问题。

## 杀毒软件警告

杀毒软件经常误报游戏修改器，本修改器也不例外。Windows Defender 可能将其报为 `Wacatac`、`Bearfoos` 等名称。原因是修改器会向其他程序注入 DLL（某些恶意软件也会这样做），而且这些文件没有代码签名证书。全部源代码都在本仓库中，您可以自行查看或构建。

1. 只从[发布页面](https://github.com/dliedke/gta6trainer/releases)下载修改器，并将 ZIP 的 SHA-256 与发布说明中的值进行比较。如果不一致，请删除该文件。
2. 为修改器单独创建一个文件夹，并且只排除该文件夹。以管理员身份在 PowerShell 中运行（请换成您自己的路径）：

   ```powershell
   Add-MpPreference -ExclusionPath 'C:\Games\gta6trainer'
   ```

3. 将 ZIP 解压到该文件夹。如果杀毒软件已经删除了某个文件，请重新解压。

Defender 不再检查被排除的文件夹，因此不要在其中存放其他文件，也切勿完全关闭杀毒软件。撤销排除：

```powershell
Remove-MpPreference -ExclusionPath 'C:\Games\gta6trainer'
```

如果您自行构建修改器，请用同样的方法排除 `build` 文件夹。

## 本 fork 的新功能

- **商店（实验性）。** 用游戏里的钱购买住宅、商铺和载具。开启**在手机应用中提供更多商品**，还可以通过游戏内手机上的 **Vice City Real Estate** 购物。游玩期间，住宅和商铺会持续带来收入。点击**前往**可直接到达任意住宅或商铺，购买前也可以。

- **体型。** 在属性页开启 **更改体型（实验性）**，拖动**脂肪**和**肌肉**滑块，即可分别让露西亚或杰森变胖、变瘦或更健壮。更改立即显示，且不会写入存档：关闭后恢复原本的体型。移植自 Kerosene，其方法源自 Modmee Character Editor 以及 KLVS 和 Z-ROX 的研究。

- **穿墙飞行。** 在玩家页开启 **穿墙飞行**，或为它设置热键，即可步行或驾车穿过任何物体飞行。WASD 朝镜头方向移动，空格 / Ctrl 上升 / 下降，Shift 加速，Alt 减速。手柄：左摇杆移动，RT / LT 上升 / 下降，A 加速。飞行时屏幕底部会显示操作按键。下方可调节 **穿墙飞行速度** 和 **穿墙飞行透明度**。关闭后从当前位置落下，落地前不会受伤。移植自 [Kerosene](https://github.com/ACDevkit/Kerosene)。

- **下雪。** 在世界页开启 **下雪（实验性）**。大片柔软的雪花飘落，无论白天还是夜晚，街道、屋顶、车辆和植物都会在几秒内变白。用 **降雪量** 和 **地面积雪** 滑块调节雪量。行人会留下脚印，车辆会留下轮胎印，有雪时不会下雨。关闭后积雪会融化。这只是视觉效果：路面不会变滑，但会占用一些性能。

- **搜索。** 在菜单顶部的 **搜索 (Ctrl+F)** 框中输入，即可在所有页中查找选项。复选框可直接在结果中切换；其他结果会打开所在页并高亮该控件。点击空的搜索框可查看最近的搜索。

- **收藏。** 点击选项旁的 ☆ 星标即可加入收藏。至少收藏一项后会出现 **收藏** 页。

- **选项热键。** 在任意标签页右键单击选项，或使用 **设置 > 选项热键**，然后按下按键（也支持 Ctrl、Shift、Alt 组合键）。之后在游戏中按该键即可开关这个选项，游戏中会短暂显示新的状态。适合 **超级跳**（玩家页）和 **爆炸弹药**（武器页），两者都移植自 Kerosene。

- **传送到联系人。** 地图页的 **联系人** 部分为 **传送到 Yasmani**、**Tyrone**、**Randy** 和 **Moses** 各提供一个按钮，落点与在其地图图标上设置标点时相同。右键单击按钮即可像选项一样为其设置热键。全新安装时，默认热键依次为 **Ctrl+F1** 到 **Ctrl+F4**。

- **启动时开启收藏。** 在 **收藏** 页勾选 **修改器启动时自动开启收藏的选项**。游戏就绪后，收藏的选项会依次开启。

- **菜单打开时暂停。** 在加载器的 **选项** 菜单中勾选 **显示修改器前先暂停游戏（Esc）**。用快捷键打开修改器时会先在游戏中按一次 Esc，关闭菜单时会再按一次 Esc 恢复游戏。游戏已暂停时请勿使用，否则 Esc 会恢复游戏。

- **手柄。** 按住 **RT (R2)** 并按 **十字键左** 打开或关闭菜单。十字键和两个摇杆都可在菜单中移动（摇杆推得越深移动越快），**A (×)** 选择，**B (○)** 返回或关闭菜单，**LB / RB (L1 / R1)** 切换标签页，**Y (△)** 将当前选中项添加到收藏或从收藏中移除。在载具上按 **X (□)** 可打开其收藏颜色。在滑块上，十字键或摇杆左 / 右调整数值。可在 **设置** 中关闭此快捷键。

- **自动更新。** 加载器启动时会在 GitHub 上检查新版本，发现新版本后会列出新功能，并先询问再安装。安装时会校验下载文件、卸载修改器、替换文件并重新启动。可在 **选项** 菜单中取消勾选 **启动时检查更新**，或点 **立即检查更新** 手动检查。拒绝某个版本后，启动时不会再提示该版本。

- **更多语言。** 英文、简体中文、德语、法语、西班牙语、意大利语、巴西葡萄牙语、荷兰语、日语和阿拉伯语。

- **自动注入。** 加载器发现游戏后会自动注入，会先等待游戏运行约 15 秒。手动卸载后，不会再次注入同一个游戏窗口。

- **关闭即卸载。** 关闭 `gta6trainer.exe` 会从它注入过的游戏中卸载修改器。

- **修改器图标。** 程序使用带红色 “T” 角标的 GTA VI 图标。

- 新的菜单快捷键：**Insert**/**Home** 打开菜单，**End** 传送到标点，可在 **设置** 页修改。

- 生命区域新增 **上帝模式** 复选框，**武器** 页新增 **所有武器无限弹药**。

## 功能

| 页面 | 主要功能 |
| --- | --- |
| 商店 | 实验性功能。可在此处或通过游戏内的手机应用（需开启）购买房产和载具。可手动收取收益，或每游玩 5 分钟自动收取一次。所有存档共享购买记录。 |
| 玩家 | 上帝模式、生命与护甲、无限体力、通缉等级与永不通缉、快速奔跑、隐身、禁止倒地、射线命中秒杀、传送到射线命中点、超级跳、穿墙飞行、BuckMe（银行）存款 |
| 属性 | 角色属性等级、体型（脂肪和肌肉）、犯罪档案与分数、伴侣关系（两者都可锁定）和现金 |
| 载具 | 按分类、收藏和最近从 329 种车型中刷车、喷漆（主颜色和副颜色）、维修、自动维修和清洁、加速、氮气、防弹轮胎、无限燃油、车门、车灯、速度表悬浮窗 |
| 武器 | 获取和装备武器、武器组合、补充弹药、无限弹药和爆炸弹药 |
| 地图 | 标点传送与自动传送、保存位置、坐标传送、撤销传送 |
| 世界 | 时间和天气控制、实验性下雪（雪花飘落、街道变白，仅视觉效果）、游戏速度（0.1x-2x）、交通和行人密度、停电效果、周边区域操作 |
| 脚本 | 你自己的 Lua 页面和自动化脚本 |
| 设置 | 语言、菜单快捷键、标点传送键和选项热键 |

界面支持英文、简体中文、德语、法语、西班牙语、意大利语、巴西葡萄牙语、荷兰语、日语和阿拉伯语。默认跟随 Windows 显示语言，不支持时使用英文。也可在加载器的 **语言** 菜单中选择。语言、收藏和设置会保存到当前 Windows 用户。

## Lua 脚本

将 `.lua` 文件放入 `%LOCALAPPDATA%\gta6master\scripts`，然后在 **脚本** 页点 **重新加载脚本**。脚本可以添加页面、开关修改器选项、调用游戏 Native 和读写内存。详见 [Lua 脚本参考](lua-scripting.zh-CN.md) 和 [示例](../examples/)。

## 命令行

```powershell
.\gta6trainer-cli.exe list
.\gta6trainer-cli.exe attach <PID>
.\gta6trainer-cli.exe detach <PID>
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
- **[Dear ImGui](https://github.com/ocornut/imgui)**、**[MinHook](https://github.com/TsudaKageyu/minhook)** 和 **[Lua](https://www.lua.org/)** 按各自许可证使用，许可证随发行 ZIP 一同提供。
- 商店中部分住宅和商铺的地址基于 **[gtadb.org](https://map.gtadb.org)** 及贡献者的地点数据（[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)，已移至门前街道）以及 jeanropke 的 **[GTAVIMap](https://jeanropke.github.io/GTAVIMap/)**。

## 提示：圆满结局

GTA VI 有一个圆满结局 **Two Years Later**（两年后），杰森和露西亚都活了下来，并和儿子在一起。下面有剧情结局的剧透。

<details>
<summary>如何达成 <b>Two Years Later</b> 结局</summary>

**1. 最后一个任务之前**

| 条件 | 要求 | 在修改器中 |
| --- | --- | --- |
| 伴侣关系 | 🔥 最高等级（4/4） | **属性** 标签页：把 **伴侣关系点数** 设为 100，点击 **应用伴侣关系**，然后打开 **锁定伴侣关系** |
| 杰森的犯罪档案 | 职业 | **属性** 标签页：在 **杰森的档案** 中选择 **职业**，然后打开 **锁定杰森的档案** |
| 露西亚的犯罪档案 | 职业 | **属性** 标签页：在 **露西亚的档案** 中选择 **职业**，然后打开 **锁定露西亚的档案** |
| BuckMe 家庭储蓄 | 2,000,000 美元 | **玩家** 标签页，**BuckMe（银行）**：存入金额，然后在游戏中转入家庭储蓄 |

钱必须存在家庭储蓄中，个人账户里的钱不算。

**2. 最终任务中的选择**

1. 射杀 Méndez，拒绝他的交易。
2. 在桥上选择 **Swim for It**（游泳逃走）。
3. 出现 **Exit**（下车）选项时，在时间结束前和露西亚一起下车。
4. 杰森必须徒手下车，不能拿武器。

**3. 圆满结局会发生什么？**

杰森被捕，露西亚成功逃脱。两年后，她用这笔钱换回了杰森的自由，两人带着儿子一起离开。

如果你已经通关，不一定要重新开始。片尾字幕之后，你仍然可以提升犯罪档案并攒钱。但伴侣关系等级会被固定，可能需要读取更早的存档。

</details>
