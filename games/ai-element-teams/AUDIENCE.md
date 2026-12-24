# 元素反应乱斗 · 团队赛 · 观众版

这份独立版包含团队赛循环赛四支队伍和决赛两支队伍的 C++ 程序和开局阵型、4 种陪练和 7 张地图。全程在自己的电脑上运行，无需在线模型或账号。

1. 安装 Python 3.10+ 和支持 C++17 的 g++（建议 GCC 11 或更高）。Windows 可使用 MinGW-w64，把编译器的 bin 目录加入 PATH。建议解压到英文路径。
2. 进入含 `server.py` 的文件夹。Windows 双击 `start.cmd` 或运行 `py -3 server.py`，Linux / macOS / WSL 运行 `python3 server.py`。
3. 打开 <http://127.0.0.1:8786/>。先用默认的黄队和绿队（决赛版）打第一局，也可以在每队的下拉框里换成别的队伍、陪练或自己的程序。首次编译需要一点时间。选择「观看 3D 回放」查看整局。
4. 进入 `games/ai-element-teams/`，打开 `README.md` 查看对战命令、队伍和地图列表。要自己参赛，修改 `workspace/my-bot/` 里的程序。想让 AI 代写，可把 `prompts/PROMPT.md` 交给编程工具。

程序在本机直接运行，没有容器隔离，请只运行你信任的源码。回放和编译缓存存放在 `output/`。软件许可见根目录 `LICENSE` 和游戏目录 `assets/CREDITS.md`。
