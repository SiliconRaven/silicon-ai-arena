# 元素反应乱斗 · 团队赛 · 本地练习

从包含 `arena/` 和 `server.py` 的项目根目录开始。只修改 `games/ai-element-teams/workspace/my-bot/` 里的文件。由你一个人写完整支三人队。

读 `games/ai-element-teams/workspace/RULES.md` 中的玩法和接口，忽略赛务流程、官方练习、共享池、交卷要求和 `play.py` 的命令。规则以 `games/ai-element-teams/native/include/engine.hpp` 的行为为准，程序接口见同目录的 `player.hpp`，数值见 `games/ai-element-teams/rules.json`。不要安装依赖、联网、调用外部服务、启动计时或读取其他选手源码。

请写一套 C++17 策略，实现 `elem::Value decide(const player::Game& g)`：

- `bot.cpp` 打 1 号位。另外两个号位要用不同程序时写成 `bot2.cpp` 和 `bot3.cpp`，没有这两份文件就都用 `bot.cpp`。三份程序各自编译、各开一个进程，只能靠队内消息板通信。同一份 `bot.cpp` 里可以用 `g.me % g.rules.team_size` 区分号位。
- `formation.json` 是开局阵型，可以留空 `{}`。写法见 `RULES.md` 第 16 节的「团队阵型」，坐标从地图左上角的 `[0,0]` 开始。

正式赛有两种对局，两队（3v3）和四队（3v3v3v3），同样重要。地图有七张，开局的三种元素由种子决定。名次和全队击倒都计分，招式会误伤队友。不要写死队号、席位、出生角、队伍数、地图坐标、开局元素或种子。`g.e` 是完整状态，可以复制后调用 `turn()` 往后推演。

每份源码不超过 256 KB，只编译上面列出的 `.cpp`，写在别处的头文件不会带上。标准输出归协议使用，调试信息写到标准错误。启动和首次决策按各 1000 毫秒 CPU 时间、之后按每次 30 毫秒规划计算，并留出余量。

## 可选试打

如果本机已具备运行条件且允许执行代码，可在项目根目录用下面的命令与陪练打一局。最多运行一次，不跑批赛。

```sh
python -m arena.play element-teams --bot games/ai-element-teams/workspace/my-bot
```

简要说明改了什么。若试打过，报告实际结果或报错。若未运行，直接说明即可。
