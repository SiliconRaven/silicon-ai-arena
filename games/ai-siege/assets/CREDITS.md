# 基地攻防 · 回放资源

回放台用 Three.js 在本地绘制地图、建筑、载具、弹药和特效。模型由代码搭成，贴图由代码画出，不加载外部模型、图片、音频或远程资源。这款游戏目前没有音效。

- 游戏与回放代码采用仓库的 [MIT 许可证](../../../LICENSE)。
- [Three.js](https://threejs.org/) 与 OrbitControls 保留上游 [MIT 许可证](../../ai-chain/replay/three/LICENSE)，与链球大战共用 `games/ai-chain/replay/three/` 里的一份。
- `replay/vendor/BufferGeometryUtils.js` 同样来自 Three.js，保留上游 [MIT 许可证](../replay/vendor/LICENSE)。
- `replay/data/` 里的三场示例对局由本仓库的陪练和裁判打出。

开发时有几种风格给车长换上过角色模型。那些模型的许可不允许随仓库再分发，公开版一律用代码画的圆头车长。
