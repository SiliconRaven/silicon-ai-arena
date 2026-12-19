# 机器人小队 · 队长美术

队长站姿和行走图分别存放在 `figures/<id>.png` 与 `figures/<id>/stride.png`。站姿沿用 AI Arena 与 Dungeon Lab 的地图小人。行走图在原小人基础上用 Codex 内置图像工具重绘，经等比缩放、脚底对齐，按左右脚各四个姿势排成一行。程序的 MIT 许可证不涵盖这些图片。**全部队长小人均不可商用。**

- `astra`、`claude`、`deepseek`、`gemini`、`glm`、`kimi`、`qwen` 的角色原画来自 B 站 UP 主 **ZipZipPipe**。衍生图片沿用原作者条款，须署名，仅限非商业用途，不可商用。
- `minimax` 沿用 SiliconRaven 在 Dungeon Lab 为 MiniMax 生成的地图小人。仅限非商业用途，不可商用。
- `sol` 由 SiliconRaven 参考 ZipZipPipe 的角色改作，按相同条件处理，须署名 ZipZipPipe，不可商用。

行走图使用 1536 × 192 透明 PNG，单格 192 × 192，朝右，脚底在第 189 行（从 0 开始）。
