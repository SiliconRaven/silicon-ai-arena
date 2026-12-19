# AI Smash · 美术与音效署名及许可

行走图 `figures/<id>/stride.png` 以原有小人为参考，用 Codex 内置图像工具重绘，沿用下列各角色署名和许可。全部角色小人和头像均不可商用。每张横排八帧，单帧 192 × 192 像素，脚底对齐。回放按角色在地面移动的距离换帧。

> **注意**：本仓库根目录的 [MIT 许可证](../../../LICENSE) 仅适用于源代码，不适用于下方的角色小人和头像。

## 1. 源自 ZipZipPipe 角色的头像和小人（不可商用）

- **涉及角色**：`astra`、`claude`、`deepseek`、`gemini`、`glm`、`grok`、`hy`、`kimi`、`sol`、`fable`
- **对应文件**：上述角色的 `avatars/<id>.png`、`figures/<id>.png` 与 `figures/<id>/*.png`
- **来源与制作说明**：角色原画来自 B 站 UP 主 **ZipZipPipe**，头像裁自立绘。小人与动作动画由仓库作者参考原画用 AI 重新生成（取自上游提交 `1eddbe3849a6f367867aa7b1f92128ec2ca6e531`）。`sol` 由仓库作者参考 ZipZipPipe 的角色改作。`fable` 由仓库作者生成，造型与 `claude` 相近，按相同条件处理。
- **许可条款**：不适用本仓库的 MIT 或 CC BY 4.0 协议，**沿用原作者 ZipZipPipe 的许可条款（仅限非商业用途，不可商用，需保留原作者署名）**。

## 2. 参考豆包官方形象生成素材（不可商用）

- **涉及角色**：`doubao`（豆包）
- **对应文件**：`avatars/doubao.png`、`figures/doubao.png` 与 `figures/doubao/*.png`
- **来源与许可条款**：由作者参考**豆包官方形象**生成，原形象权益归属其官方权利人。不适用本仓库的 MIT 或 CC BY 4.0 协议，**仅限非商业用途（不可商用）**。

## 3. 场景与特效（CC BY 4.0，可商用，不含角色）

- **对应文件**：全部 `stage/*.png`（`bg_far.png`、`bg_sky.png`、`island.png`、`platform.png`）与 `fx/*.png`（`hit_big.png`、`hit_small.png`、`hook.png`、`ko.png`、`wave.png`）
- **来源**：由仓库作者（SiliconRaven）自行使用 AI 图像生成工具原创制作。
- **许可条款**：采用 **[CC BY 4.0（知识共享 署名 4.0 国际许可协议）](https://creativecommons.org/licenses/by/4.0/deed.zh-hans)** 发布——允许自由复制、修改、分发及**商业使用**，只需保留原作者署名（SiliconRaven）并标明是否做了修改。

## 4. 回放音效（CC0）

回放选用 [Kenney](https://www.kenney.nl/) 的 Impact Sounds 和 Sci-Fi Sounds 中的 7 个 Ogg Vorbis 采样，按 [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/) 发布。[samples.js](../replay/samples.js) 内含采样的 Base64 编码和两份原始许可说明。CC0 只适用于这些采样。
