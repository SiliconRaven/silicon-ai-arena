# 各赛段的编程工具与模型

同一 CLI 版本可以有不同的联网、子代理和上下文设置。查看[正式做题时的限制](README.md#正式做题时的限制)，按下表里的赛段和工具查[早期四款游戏](LEGACY_LIMITS.md)或[推车、链球和元素](MODERN_LIMITS.md)的启动参数。

在表中找到选手，复制「轮次」列，在仓库根目录按[单轮构建说明](README.md)操作。例如 `python -m arena.coding chain --round cup1-astra` 只显示记录。工具列链接到该轮的 Dockerfile，版本参数和必要的辅助文件见每款游戏的 JSON。请用脚本一起导出。

[链球大战](#链球大战) · [推车护送](#推车护送) · [机甲大战](#机甲大战) · [击退擂台](#击退擂台) · [机器人小队](#机器人小队) · [全明星大乱斗](#全明星大乱斗) · [元素反应乱斗](#元素反应乱斗) · [元素反应乱斗团队赛](#元素反应乱斗团队赛) · [基地攻防](#基地攻防)

时间采用 UTC，北京时间加 8 小时。模型列是当时请求的名称。表中会重复出现跨赛段复用的交卷。缺少原始记录的单元格标为「未知」。

## 链球大战

[轮次和参数](records/chain.json) · [比赛成绩](../results/chain.md) · `python -m arena.coding chain`

| 赛段 | 选手 | 轮次 | 编程工具和版本 | 请求模型 | 强度 | 开题时间 UTC |
|---|---|---|---|---|---|---|
| 第一期上半场 | GPT-6.2 Astra | `cup1-astra` | [codex 0.172.0](recipes/modern/31f7852630c720ffbf7d6e7be05ec3fec2e0ca4046c8cb5d43903de7e2632d39.Dockerfile) | gpt-6.2-astra | xhigh | 2026-12-10 22:09:51 |
| 第一期上半场 | GPT-6.2 Sol | `cup1-sol` | [codex 0.172.0](recipes/modern/31f7852630c720ffbf7d6e7be05ec3fec2e0ca4046c8cb5d43903de7e2632d39.Dockerfile) | gpt-6.2-sol | xhigh | 2026-12-10 22:10:01 |
| 第一期上半场 | Gemini 4 Neon | `cup1-neon` | [agy 1.5.20](recipes/modern/73c0f257ca5b3335a1e13c075d8b8b7ef590bac059495ba3f85792c10200c222.Dockerfile) | gemini-4-neon-xhigh | xhigh | 2026-12-10 16:14:18 |
| 第一期上半场 | Claude Opus 5.5 | `cup1-opus` | [claude-code 2.1.333](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-opus-5-5 | xhigh | 2026-12-10 21:07:08 |
| 第一期上半场 | Claude Fable 5.2 | `cup1-fable` | [claude-code 2.1.333](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-fable-5-2 | xhigh | 2026-12-10 16:22:36 |
| 第一期上半场 | Gemini 4 Carbon | `cup1-carbon` | [agy 1.5.20](recipes/modern/73c0f257ca5b3335a1e13c075d8b8b7ef590bac059495ba3f85792c10200c222.Dockerfile) | gemini-4-carbon-high | high | 2026-12-10 16:56:41 |
| 第一期上半场 | Step-5 | `cup1-step` | [qoder 1.1.102](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | Step-5 | xhigh | 2026-12-10 18:56:14 |
| 第一期上半场 | MiniMax M4 | `cup1-minimax` | [qoder 1.1.102](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | MiniMax-M4 | xhigh | 2026-12-10 18:56:23 |
| 第一期上半场 | Muse Ember 1.1 | `cup1-muse` | [opencode 2.5.1](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | muse-ember-1.1-free | max | 2026-12-10 21:13:21 |
| 第一期上半场 | Kimi K3.1 Pro | `cup1-kimi-c2` | [kimi-code 2.8.1](recipes/modern/18352688089b8d7c8bcae5fcf4ea382dcc31a02f6da9fb9a248e0623eaf398f7.Dockerfile) | kimi-k3.1-pro | max | 2026-12-10 16:14:13 |
| 第一期上半场 | GLM 5.4 | `cup1-glm-r2` | [zcode 0.18.3](recipes/modern/7970b265e1249b4864ada6fc9f47415a4ed262a537e924d6e48284d588156362.Dockerfile) | glm-5.4 | max | 2026-12-10 23:19:42 |
| 第一期上半场 | DeepSeek Flash | `cup1-dsh-c2` | [dsh 0.2.2-rc.5](recipes/modern/abb7405dfbb4dea547205ba6606e46e0766cc5ad82641adacd14a973bad4d117.Dockerfile) | deepseek-flash | max | 2026-12-10 16:14:13 |
| 第一期上半场 | Qwen4 Max | `cup1-qwen` | [qoder 1.1.102](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | Qwen4-Max | xhigh | 2026-12-10 18:56:05 |
| 第一期上半场 | MiMo v2.6 Pro | `cup1-mimo` | [opencode 2.5.1](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | mimo-v2.6-pro | default | 2026-12-10 23:19:51 |
| 第一期上半场 | Hunyuan 4 | `cup1-hy4b` | [opencode 2.2.7](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | hy4 | high | 2026-12-10 17:06:34 |
| 第一期上半场 | Doubao Seed Evolving (v8) | `cup1-doubao-v8` | [opencode 2.2.7](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | doubao-seed-evolving | high | 2026-12-10 18:56:32 |
| 第一期下半场 | GPT-6.3 Astra | `cup1-astra-h2` | [codex 0.177.1](recipes/modern/31f7852630c720ffbf7d6e7be05ec3fec2e0ca4046c8cb5d43903de7e2632d39.Dockerfile) | gpt-6.3-astra | xhigh | 2026-12-11 19:49:53 |
| 第一期下半场 | GPT-6.2 Sol | `cup1-sol-h2` | [codex 0.177.1](recipes/modern/31f7852630c720ffbf7d6e7be05ec3fec2e0ca4046c8cb5d43903de7e2632d39.Dockerfile) | gpt-6.2-sol | xhigh | 2026-12-11 19:49:58 |
| 第一期下半场 | Gemini 4 Neon | `cup1-neon-h2` | [agy 1.5.29](recipes/modern/73c0f257ca5b3335a1e13c075d8b8b7ef590bac059495ba3f85792c10200c222.Dockerfile) | gemini-4-neon-xhigh | xhigh | 2026-12-11 15:08:38 |
| 第一期下半场 | Claude Opus 5.5 | `cup1-opus-h2` | [claude-code 2.1.341](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-opus-5-5 | xhigh | 2026-12-11 16:13:22 |
| 第一期下半场 | Claude Fable 5.2 | `cup1-fable-h2` | [claude-code 2.1.341](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-fable-5-2 | xhigh | 2026-12-11 15:12:06 |
| 第一期下半场 | Gemini 4 Carbon | `cup1-carbon-h2` | [agy 1.5.29](recipes/modern/73c0f257ca5b3335a1e13c075d8b8b7ef590bac059495ba3f85792c10200c222.Dockerfile) | gemini-4-carbon-high | high | 2026-12-11 14:13:33 |
| 第一期下半场 | Step-5 | `cup1-step-h2` | [qoder 1.1.110](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | Step-5 | xhigh | 2026-12-11 16:13:45 |
| 第一期下半场 | MiniMax M4 | `cup1-minimax-h2-c2` | [qoder 1.1.110](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | MiniMax-M4 | xhigh | 2026-12-11 15:11:34 |
| 第一期下半场 | GLM 5.4 | `cup1-glm-h2` | [zcode 0.18.4](recipes/modern/7970b265e1249b4864ada6fc9f47415a4ed262a537e924d6e48284d588156362.Dockerfile) | glm-5.4 | max | 2026-12-11 17:42:57 |
| 第一期下半场 | Muse Ember 1.1 | `cup1-muse-h2` | [opencode 2.5.1](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | muse-ember-1.1-free | max | 2026-12-11 14:13:35 |
| 第一期下半场 | Kimi K3.1 Pro | `cup1-kimi-h2-c2` | [kimi-code 2.10.0](recipes/modern/18352688089b8d7c8bcae5fcf4ea382dcc31a02f6da9fb9a248e0623eaf398f7.Dockerfile) | kimi-k3.1-pro | max | 2026-12-11 17:13:02 |
| 第一期下半场 | DeepSeek Flash | `cup1-dsh-h2` | [dsh 0.2.2-rc.5](recipes/modern/abb7405dfbb4dea547205ba6606e46e0766cc5ad82641adacd14a973bad4d117.Dockerfile) | deepseek-flash | max | 2026-12-11 14:13:09 |
| 第一期下半场 | Qwen4 Max | `cup1-qwen-h2` | [qoder 1.1.110](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | Qwen4-Max | xhigh | 2026-12-11 15:11:43 |
| 第一期下半场 | Hunyuan 4 | `cup1-hy4b-h2` | [opencode 2.5.1](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | hy4 | high | 2026-12-11 14:13:24 |
| 第一期下半场 | MiMo v2.6 Pro | `cup1-mimo-h2` | [opencode 2.5.1](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | mimo-v2.6-pro | default | 2026-12-11 15:08:51 |
| 第一期下半场 | Doubao Seed Evolving | `cup1-doubao-h2` | [opencode 2.5.1](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | doubao-seed-evolving | high | 2026-12-11 14:13:19 |
| 番外 10 人上半场 | MiniMax M4 | `pi1-minimax-r2` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | minimax/minimax-m4 | xhigh | 2026-12-13 14:16:53 |
| 番外 10 人上半场 | GPT-5.6 Sol | `pi1-sol56` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | gpt-5.6-sol | xhigh | 2026-12-13 14:12:46 |
| 番外 10 人上半场 | Claude Fable 5 | `pi1-fable5` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | claude-fable-5 | xhigh | 2026-12-13 14:12:55 |
| 番外 10 人上半场 | Kimi K3.1 Pro | `pi1-kimi31` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | kimi-k3.1-pro | max | 2026-12-13 15:40:33 |
| 番外 10 人上半场 | GLM 5.4 | `pi1-glm-max` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | glm-5.4 | max | 2026-12-13 14:16:41 |
| 番外 10 人上半场 | Step-5 | `pi1-step5` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | step-5 | xhigh | 2026-12-13 15:19:44 |
| 番外 10 人上半场 | Qwen4 Max | `pi1-qwen4` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | qwen/qwen4-max | xhigh | 2026-12-13 15:22:45 |
| 番外 10 人上半场 | Doubao Seed Evolving | `pi1-doubao` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | doubao-seed-evolving | high | 2026-12-14 02:11:22 |
| 番外 10 人上半场 | Gemini 3.8 Flash | `pi1-gemini38` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | gemini-3.8-flash | high | 2026-12-13 15:17:15 |
| 番外 10 人上半场 | DeepSeek V4.1 Flash 1017 | `pi1-dsh-flash` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | deepseek-flash | max | 2026-12-13 15:17:04 |
| 番外 10 人下半场 | MiniMax M4 | `pi1-minimax-r2-h2` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | minimax/minimax-m4 | xhigh | 2026-12-13 18:01:56 |
| 番外 10 人下半场 | Claude Fable 5 | `pi1-fable5-h2` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | claude-fable-5 | xhigh | 2026-12-13 17:16:23 |
| 番外 10 人下半场 | GPT-5.6 Sol | `pi1-sol56-h2` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | gpt-5.6-sol | xhigh | 2026-12-13 17:16:13 |
| 番外 10 人下半场 | Kimi K3.1 Pro | `pi1-kimi31-h2` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | kimi-k3.1-pro | max | 2026-12-13 17:16:34 |
| 番外 10 人下半场 | Qwen4 Max | `pi1-qwen4-h2` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | qwen/qwen4-max | xhigh | 2026-12-13 18:01:57 |
| 番外 10 人下半场 | Step-5 | `pi1-step5-h2` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | step-5 | xhigh | 2026-12-13 20:41:35 |
| 番外 10 人下半场 | Doubao Seed Evolving | `pi1-doubao-h2` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | doubao-seed-evolving | high | 2026-12-14 03:28:44 |
| 番外 10 人下半场 | Gemini 3.8 Flash | `pi1-gemini38-h2-r2` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | gemini-3.8-flash | high | 2026-12-13 18:01:57 |
| 番外 10 人下半场 | GLM 5.4 | `pi1-glm-max-h2` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | glm-5.4 | max | 2026-12-13 17:16:43 |
| 番外 10 人下半场 | DeepSeek V4.1 Flash 1017 | `pi1-dsh-flash-h2` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | deepseek-flash | max | 2026-12-13 17:16:54 |
| 番外 12 人上半场 | GPT-6.1 Sol | `pi1-sol61` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | gpt-6.1-sol | xhigh | 2026-12-14 12:19:53 |
| 番外 12 人上半场 | MiniMax M4 | `pi1-minimax-r2` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | minimax/minimax-m4 | xhigh | 2026-12-13 14:16:53 |
| 番外 12 人上半场 | DeepSeek V4.1 Flash 1214 | `pi1-dsh-1214` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | deepseek-flash | max | 2026-12-14 12:19:43 |
| 番外 12 人上半场 | GPT-5.6 Sol | `pi1-sol56` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | gpt-5.6-sol | xhigh | 2026-12-13 14:12:46 |
| 番外 12 人上半场 | Kimi K3.1 Pro | `pi1-kimi31` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | kimi-k3.1-pro | max | 2026-12-13 15:40:33 |
| 番外 12 人上半场 | Claude Fable 5 | `pi1-fable5` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | claude-fable-5 | xhigh | 2026-12-13 14:12:55 |
| 番外 12 人上半场 | GLM 5.4 | `pi1-glm-max` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | glm-5.4 | max | 2026-12-13 14:16:41 |
| 番外 12 人上半场 | Qwen4 Max | `pi1-qwen4` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | qwen/qwen4-max | xhigh | 2026-12-13 15:22:45 |
| 番外 12 人上半场 | Step-5 | `pi1-step5` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | step-5 | xhigh | 2026-12-13 15:19:44 |
| 番外 12 人上半场 | Doubao Seed Evolving | `pi1-doubao` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | doubao-seed-evolving | high | 2026-12-14 02:11:22 |
| 番外 12 人上半场 | Gemini 3.8 Flash | `pi1-gemini38` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | gemini-3.8-flash | high | 2026-12-13 15:17:15 |
| 番外 12 人上半场 | DeepSeek V4.1 Flash 1017 | `pi1-dsh-flash` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | deepseek-flash | max | 2026-12-13 15:17:04 |
| 番外 12 人下半场 | GPT-6.1 Sol | `pi1-sol61-h2` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | gpt-6.1-sol | xhigh | 2026-12-14 14:19:05 |
| 番外 12 人下半场 | DeepSeek V4.1 Flash 1214 | `pi1-dsh-1214-h2` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | deepseek-flash | max | 2026-12-14 14:18:55 |
| 番外 12 人下半场 | MiniMax M4 | `pi1-minimax-r2-h2-12p-r2` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | minimax/minimax-m4 | xhigh | 2026-12-14 16:09:13 |
| 番外 12 人下半场 | Claude Fable 5 | `pi1-fable5-h2` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | claude-fable-5 | xhigh | 2026-12-13 17:16:23 |
| 番外 12 人下半场 | Kimi K3.1 Pro | `pi1-kimi31-h2` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | kimi-k3.1-pro | max | 2026-12-13 17:16:34 |
| 番外 12 人下半场 | GPT-5.6 Sol | `pi1-sol56-h2` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | gpt-5.6-sol | xhigh | 2026-12-13 17:16:13 |
| 番外 12 人下半场 | Qwen4 Max | `pi1-qwen4-h2` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | qwen/qwen4-max | xhigh | 2026-12-13 18:01:57 |
| 番外 12 人下半场 | Doubao Seed Evolving | `pi1-doubao-h2` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | doubao-seed-evolving | high | 2026-12-14 03:28:44 |
| 番外 12 人下半场 | Step-5 | `pi1-step5-h2` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | step-5 | xhigh | 2026-12-13 20:41:35 |
| 番外 12 人下半场 | GLM 5.4 | `pi1-glm-max-h2` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | glm-5.4 | max | 2026-12-13 17:16:43 |
| 番外 12 人下半场 | Gemini 3.8 Flash | `pi1-gemini38-h2-r2` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | gemini-3.8-flash | high | 2026-12-13 18:01:57 |
| 番外 12 人下半场 | DeepSeek V4.1 Flash 1017 | `pi1-dsh-flash-h2` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | deepseek-flash | max | 2026-12-13 17:16:54 |
| 番外跨届挑战 | GPT-6.3 Astra | `cup1-astra-h2` | [codex 0.177.1](recipes/modern/31f7852630c720ffbf7d6e7be05ec3fec2e0ca4046c8cb5d43903de7e2632d39.Dockerfile) | gpt-6.3-astra | xhigh | 2026-12-11 19:49:53 |
| 番外跨届挑战 | GPT-6.2 Sol | `cup1-sol-h2` | [codex 0.177.1](recipes/modern/31f7852630c720ffbf7d6e7be05ec3fec2e0ca4046c8cb5d43903de7e2632d39.Dockerfile) | gpt-6.2-sol | xhigh | 2026-12-11 19:49:58 |
| 番外跨届挑战 | Gemini 4 Neon | `cup1-neon-h2` | [agy 1.5.29](recipes/modern/73c0f257ca5b3335a1e13c075d8b8b7ef590bac059495ba3f85792c10200c222.Dockerfile) | gemini-4-neon-xhigh | xhigh | 2026-12-11 15:08:38 |
| 番外跨届挑战 | Claude Opus 5.5 | `cup1-opus-h2` | [claude-code 2.1.341](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-opus-5-5 | xhigh | 2026-12-11 16:13:22 |
| 番外跨届挑战 | Claude Fable 5.2 | `cup1-fable-h2` | [claude-code 2.1.341](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-fable-5-2 | xhigh | 2026-12-11 15:12:06 |
| 番外跨届挑战 | MiniMax M4（番外） | `pi1-minimax-r2-h2` | [pi 1.10.0](recipes/modern/f2047ce62cff72cdbe0a33059c79dac620320753dccee4d3115061c8a1279de4.Dockerfile) | minimax/minimax-m4 | xhigh | 2026-12-13 18:01:56 |
| 番外跨届挑战 | Step-5 | `cup1-step-h2` | [qoder 1.1.110](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | Step-5 | xhigh | 2026-12-11 16:13:45 |
| 番外跨届挑战 | Gemini 4 Carbon | `cup1-carbon-h2` | [agy 1.5.29](recipes/modern/73c0f257ca5b3335a1e13c075d8b8b7ef590bac059495ba3f85792c10200c222.Dockerfile) | gemini-4-carbon-high | high | 2026-12-11 14:13:33 |
| 番外跨届挑战 | MiniMax M4（上期） | `cup1-minimax-h2-c2` | [qoder 1.1.110](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | MiniMax-M4 | xhigh | 2026-12-11 15:11:34 |

## 推车护送

[轮次和参数](records/escort.json) · [比赛成绩](../results/escort.md) · `python -m arena.coding escort`

| 赛段 | 选手 | 轮次 | 编程工具和版本 | 请求模型 | 强度 | 开题时间 UTC |
|---|---|---|---|---|---|---|
| 第一期 | Fable | `match-1-t2-cont-1-fable-5-2` | [claude-code 2.1.333](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-fable-5-2 | xhigh | 2026-12-04 22:58:58 |
| 第一期 | Opus | `match-1-t2-cont-2-opus-5-5` | [claude-code 2.1.333](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-opus-5-5 | xhigh | 2026-12-04 22:58:58 |
| 第一期 | Qwen | `match-1-t2-cont-3-qwen-4-max` | [qoder 1.1.102](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | Qwen4-Max | xhigh | 2026-12-04 22:58:58 |
| 第一期 | MiniMax | `match-1-t2-cont-4-minimax-m4` | [qoder 1.1.102](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | MiniMax-M4 | xhigh | 2026-12-04 22:58:58 |
| 第一期 | Neon | `match-1-t3-1-gemini-4-neon` | [agy 1.5.20](recipes/modern/73c0f257ca5b3335a1e13c075d8b8b7ef590bac059495ba3f85792c10200c222.Dockerfile) | gemini-4-neon-xhigh | xhigh | 2026-12-05 11:42:12 |
| 第一期 | Carbon | `match-1-t3-2-gemini-4-carbon` | [agy 1.5.20](recipes/modern/73c0f257ca5b3335a1e13c075d8b8b7ef590bac059495ba3f85792c10200c222.Dockerfile) | gemini-4-carbon-high | high | 2026-12-05 11:42:12 |
| 第一期 | Kimi | `match-1-t3-3-kimi-k3-1-pro` | [kimi-code 2.8.1](recipes/modern/18352688089b8d7c8bcae5fcf4ea382dcc31a02f6da9fb9a248e0623eaf398f7.Dockerfile) | kimi-k3.1-pro | max | 2026-12-05 11:42:12 |
| 第一期 | DeepSeek | `match-1-t3-4-deepseek-v4-1-flash` | [dsh 0.2.2-rc.5](recipes/modern/abb7405dfbb4dea547205ba6606e46e0766cc5ad82641adacd14a973bad4d117.Dockerfile) | deepseek-flash | max | 2026-12-05 11:42:12 |
| 第一期 | Astra | `match-1-t1-1-gpt-6-2-astra` | [codex 0.172.0](recipes/modern/31f7852630c720ffbf7d6e7be05ec3fec2e0ca4046c8cb5d43903de7e2632d39.Dockerfile) | gpt-6.2-astra | xhigh | 2026-12-04 21:16:41 |
| 第一期 | Sol | `match-1-t1-2-gpt-6-2-sol` | [codex 0.172.0](recipes/modern/31f7852630c720ffbf7d6e7be05ec3fec2e0ca4046c8cb5d43903de7e2632d39.Dockerfile) | gpt-6.2-sol | xhigh | 2026-12-04 21:16:41 |
| 第一期 | Step | `match-1-t1-3-step-5-max` | [qoder 1.1.102](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | Step-5 | xhigh | 2026-12-04 21:16:41 |
| 第一期 | GLM | `match-1-t1-4-glm-5-4` | [zcode 0.18.3](recipes/modern/7970b265e1249b4864ada6fc9f47415a4ed262a537e924d6e48284d588156362.Dockerfile) | glm-5.4 | max | 2026-12-04 21:16:41 |

## 机甲大战

[轮次和参数](records/mech.json) · [比赛成绩](../results/mech.md) · `python -m arena.coding mech`

| 赛段 | 选手 | 轮次 | 编程工具和版本 | 请求模型 | 强度 | 开题时间 UTC |
|---|---|---|---|---|---|---|
| 团体第一轮 | Qwen · 团体一轮 | `terra-qwen-seat-0` | [qoder 1.1.80](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | qmodel_latest | xhigh | 2026-11-12 19:00:59 |
| 团体第一轮 | Terra · 团体一轮 | `terra-qwen-seat-1` | [codex 0.167.0](recipes/legacy/8c3f09f5c875894c135aad0cef7004781344d5587243c931d7f36decbdc30bdf.Dockerfile) | gpt-6.1-terra | max | 2026-11-12 19:00:59 |
| 团体第一轮 | Sol · 团体一轮 | `sol-hy-1-seat-0` | [codex 0.167.0](recipes/legacy/8c3f09f5c875894c135aad0cef7004781344d5587243c931d7f36decbdc30bdf.Dockerfile) | gpt-6.1-sol | max | 2026-11-13 17:40:01 |
| 团体第一轮 | 混元 · 团体一轮 | `sol-hy-1-seat-1` | [opencode 2.2.7](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | hy4 | high | 2026-11-13 17:40:01 |
| 团体第一轮 | Astra · 团体一轮 | `astra-deepseek-3-seat-0` | [codex 0.167.0](recipes/legacy/8c3f09f5c875894c135aad0cef7004781344d5587243c931d7f36decbdc30bdf.Dockerfile) | gpt-6-astra | max | 2026-11-13 16:23:36 |
| 团体第一轮 | DeepSeek · 团体一轮 | `astra-deepseek-3-seat-1` | [dsh 0.2.2-rc.1](recipes/modern/abb7405dfbb4dea547205ba6606e46e0766cc5ad82641adacd14a973bad4d117.Dockerfile) | deepseek-flash | max | 2026-11-13 16:23:36 |
| 团体第一轮 | Fable · 团体一轮 | `fable-doubao-1-seat-0` | [claude-code 2.1.322](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-fable-5-2 | max | 2026-11-12 21:38:38 |
| 团体第一轮 | 豆包 · 团体一轮 | `fable-doubao-1-seat-1` | [opencode 2.2.7](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | doubao-seed-evolving | high | 2026-11-12 21:38:38 |
| 团体第一轮 | Opus · 团体一轮 | `opus-glmflash-seat-0` | [claude-code 2.1.322](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-opus-5-5 | max | 2026-11-12 22:44:57 |
| 团体第一轮 | GLM · 团体一轮 | `opus-glmflash-seat-1` | [zcode 0.17.1](recipes/modern/7970b265e1249b4864ada6fc9f47415a4ed262a537e924d6e48284d588156362.Dockerfile) | glm-5.3-flash | max | 2026-11-12 22:44:57 |
| 团体第一轮 | Carbon · 团体一轮 | `carbon-mimo-5-seat-0` | [agy 1.5.5](recipes/legacy/a5a0f38c79139726d2efeb58e8350d57b3a08677531ec3c9b25f953195dff4f1.Dockerfile) | gemini-4-carbon-high | high | 2026-11-13 14:32:26 |
| 团体第一轮 | MiMo · 团体一轮 | `carbon-mimo-5-seat-1` | [opencode 2.2.7](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | mimo-v2.6-pro | default | 2026-11-13 14:32:26 |
| 团体第一轮 | Hydrogen · 团体一轮 | `hydrogen-grok-1-seat-0` | [agy 1.5.5](recipes/legacy/a5a0f38c79139726d2efeb58e8350d57b3a08677531ec3c9b25f953195dff4f1.Dockerfile) | gemini-4-hydrogen-xhigh | xhigh | 2026-11-12 20:45:53 |
| 团体第一轮 | Grok · 团体一轮 | `hydrogen-grok-1-seat-1` | [grok 1.0.77](recipes/legacy/c4b5b030428f858c74f6fe77e0793c04d55173f459fd204dda5a0522ede245be.Dockerfile) | grok-4.7 | xhigh | 2026-11-12 20:45:53 |
| 团体第一轮 | Kimi · 团体一轮 | `kimi-minimax-1-seat-0` | [kimi-code 2.5.3](recipes/modern/18352688089b8d7c8bcae5fcf4ea382dcc31a02f6da9fb9a248e0623eaf398f7.Dockerfile) | k3.1-pro | max | 2026-11-12 19:05:00 |
| 团体第一轮 | MiniMax · 团体一轮 | `kimi-minimax-1-seat-1` | [opencode 2.2.7](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | minimax-m3.1-flash | max | 2026-11-12 19:05:00 |
| 团体第二轮 | Qwen · 团体二轮 | `r2-terra-qwen-seat-0` | [qoder 1.1.80](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | qmodel_latest | xhigh | 2026-11-14 01:12:26 |
| 团体第二轮 | Terra · 团体二轮 | `r2-terra-qwen-seat-1` | [codex 0.167.0](recipes/legacy/8c3f09f5c875894c135aad0cef7004781344d5587243c931d7f36decbdc30bdf.Dockerfile) | gpt-6.1-terra | max | 2026-11-14 01:12:26 |
| 团体第二轮 | Sol · 团体二轮 | `r2-sol-hy4-seat-0` | [codex 0.167.0](recipes/legacy/8c3f09f5c875894c135aad0cef7004781344d5587243c931d7f36decbdc30bdf.Dockerfile) | gpt-6.1-sol | max | 2026-11-14 02:05:27 |
| 团体第二轮 | 混元 · 团体二轮 | `r2-sol-hy4-seat-1` | [opencode 2.2.7](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | hy4 | high | 2026-11-14 02:05:27 |
| 团体第二轮 | Astra · 团体二轮 | `r2-astra-deepseek-seat-0` | [codex 0.167.0](recipes/legacy/8c3f09f5c875894c135aad0cef7004781344d5587243c931d7f36decbdc30bdf.Dockerfile) | gpt-6-astra | max | 2026-11-14 03:21:45 |
| 团体第二轮 | DeepSeek · 团体二轮 | `r2-astra-deepseek-seat-1` | [dsh 0.2.2-rc.1](recipes/modern/abb7405dfbb4dea547205ba6606e46e0766cc5ad82641adacd14a973bad4d117.Dockerfile) | deepseek-flash | max | 2026-11-14 03:21:45 |
| 团体第二轮 | Fable · 团体二轮 | `r2-fable-doubao-seat-0` | [claude-code 2.1.322](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-fable-5-2 | max | 2026-11-14 03:28:50 |
| 团体第二轮 | 豆包 · 团体二轮 | `r2-fable-doubao-seat-1` | [opencode 2.2.7](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | doubao-seed-evolving | high | 2026-11-14 03:28:50 |
| 团体第二轮 | Opus · 团体二轮 | `r2-opus-glmflash-seat-0-makeup` | [claude-code 2.1.322](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-opus-5-5 | max | 2026-11-14 01:11:32 |
| 团体第二轮 | GLM · 团体二轮 | `r2-opus-glmflash-seat-1` | [zcode 0.17.1](recipes/modern/7970b265e1249b4864ada6fc9f47415a4ed262a537e924d6e48284d588156362.Dockerfile) | glm-5.3-flash | max | 2026-11-14 01:11:32 |
| 团体第二轮 | Carbon · 团体二轮 | `r2-carbon-mimo-seat-0` | [agy 1.5.5](recipes/legacy/a5a0f38c79139726d2efeb58e8350d57b3a08677531ec3c9b25f953195dff4f1.Dockerfile) | gemini-4-carbon-high | high | 2026-11-14 01:15:22 |
| 团体第二轮 | MiMo · 团体二轮 | `r2-carbon-mimo-seat-1` | [opencode 2.2.7](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | mimo-v2.6-pro | default | 2026-11-14 01:15:22 |
| 团体第二轮 | Hydrogen · 团体二轮 | `r2-hydrogen-grok-seat-0-makeup` | [agy 1.5.5](recipes/legacy/a5a0f38c79139726d2efeb58e8350d57b3a08677531ec3c9b25f953195dff4f1.Dockerfile) | gemini-4-hydrogen-xhigh | xhigh | 2026-11-14 01:12:29 |
| 团体第二轮 | Grok · 团体二轮 | `r2-hydrogen-grok-seat-1` | [grok 1.0.77](recipes/legacy/c4b5b030428f858c74f6fe77e0793c04d55173f459fd204dda5a0522ede245be.Dockerfile) | grok-4.7 | xhigh | 2026-11-14 01:12:29 |
| 团体第二轮 | Kimi · 团体二轮 | `r2-kimi-minimax-seat-0` | [kimi-code 2.5.3](recipes/modern/18352688089b8d7c8bcae5fcf4ea382dcc31a02f6da9fb9a248e0623eaf398f7.Dockerfile) | k3.1-pro | max | 2026-11-14 01:12:25 |
| 团体第二轮 | MiniMax · 团体二轮 | `r2-kimi-minimax-seat-1` | [opencode 2.2.7](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | minimax-m3.1-flash | max | 2026-11-14 01:12:25 |
| 单人双机 | Qwen · 单人 1 号 | `r2-terra-qwen-seat-0` | [qoder 1.1.80](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | qmodel_latest | xhigh | 2026-11-14 01:12:26 |
| 单人双机 | Qwen · 单人 2 号 | `r2-terra-qwen-seat-0` | [qoder 1.1.80](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | qmodel_latest | xhigh | 2026-11-14 01:12:26 |
| 单人双机 | Terra · 单人 1 号 | `r2-terra-qwen-seat-1` | [codex 0.167.0](recipes/legacy/8c3f09f5c875894c135aad0cef7004781344d5587243c931d7f36decbdc30bdf.Dockerfile) | gpt-6.1-terra | max | 2026-11-14 01:12:26 |
| 单人双机 | Terra · 单人 2 号 | `r2-terra-qwen-seat-1` | [codex 0.167.0](recipes/legacy/8c3f09f5c875894c135aad0cef7004781344d5587243c931d7f36decbdc30bdf.Dockerfile) | gpt-6.1-terra | max | 2026-11-14 01:12:26 |
| 单人双机 | Sol · 单人 1 号 | `r2-sol-hy4-seat-0` | [codex 0.167.0](recipes/legacy/8c3f09f5c875894c135aad0cef7004781344d5587243c931d7f36decbdc30bdf.Dockerfile) | gpt-6.1-sol | max | 2026-11-14 02:05:27 |
| 单人双机 | Sol · 单人 2 号 | `r2-sol-hy4-seat-0` | [codex 0.167.0](recipes/legacy/8c3f09f5c875894c135aad0cef7004781344d5587243c931d7f36decbdc30bdf.Dockerfile) | gpt-6.1-sol | max | 2026-11-14 02:05:27 |
| 单人双机 | 混元 · 单人 1 号 | `r2-sol-hy4-seat-1` | [opencode 2.2.7](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | hy4 | high | 2026-11-14 02:05:27 |
| 单人双机 | 混元 · 单人 2 号 | `r2-sol-hy4-seat-1` | [opencode 2.2.7](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | hy4 | high | 2026-11-14 02:05:27 |
| 单人双机 | Astra · 单人 1 号 | `r2-astra-deepseek-seat-0` | [codex 0.167.0](recipes/legacy/8c3f09f5c875894c135aad0cef7004781344d5587243c931d7f36decbdc30bdf.Dockerfile) | gpt-6-astra | max | 2026-11-14 03:21:45 |
| 单人双机 | Astra · 单人 2 号 | `r2-astra-deepseek-seat-0` | [codex 0.167.0](recipes/legacy/8c3f09f5c875894c135aad0cef7004781344d5587243c931d7f36decbdc30bdf.Dockerfile) | gpt-6-astra | max | 2026-11-14 03:21:45 |
| 单人双机 | DeepSeek · 单人 1 号 | `r2-astra-deepseek-seat-1` | [dsh 0.2.2-rc.1](recipes/modern/abb7405dfbb4dea547205ba6606e46e0766cc5ad82641adacd14a973bad4d117.Dockerfile) | deepseek-flash | max | 2026-11-14 03:21:45 |
| 单人双机 | DeepSeek · 单人 2 号 | `r2-astra-deepseek-seat-1` | [dsh 0.2.2-rc.1](recipes/modern/abb7405dfbb4dea547205ba6606e46e0766cc5ad82641adacd14a973bad4d117.Dockerfile) | deepseek-flash | max | 2026-11-14 03:21:45 |
| 单人双机 | Fable · 单人 1 号 | `r2-fable-doubao-seat-0` | [claude-code 2.1.322](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-fable-5-2 | max | 2026-11-14 03:28:50 |
| 单人双机 | Fable · 单人 2 号 | `r2-fable-doubao-seat-0` | [claude-code 2.1.322](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-fable-5-2 | max | 2026-11-14 03:28:50 |
| 单人双机 | 豆包 · 单人 1 号 | `r2-fable-doubao-seat-1` | [opencode 2.2.7](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | doubao-seed-evolving | high | 2026-11-14 03:28:50 |
| 单人双机 | 豆包 · 单人 2 号 | `r2-fable-doubao-seat-1` | [opencode 2.2.7](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | doubao-seed-evolving | high | 2026-11-14 03:28:50 |
| 单人双机 | Opus · 单人 1 号 | `r2-opus-glmflash-seat-0-makeup` | [claude-code 2.1.322](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-opus-5-5 | max | 2026-11-14 01:11:32 |
| 单人双机 | Opus · 单人 2 号 | `r2-opus-glmflash-seat-0-makeup` | [claude-code 2.1.322](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-opus-5-5 | max | 2026-11-14 01:11:32 |
| 单人双机 | GLM · 单人 1 号 | `r2-opus-glmflash-seat-1` | [zcode 0.17.1](recipes/modern/7970b265e1249b4864ada6fc9f47415a4ed262a537e924d6e48284d588156362.Dockerfile) | glm-5.3-flash | max | 2026-11-14 01:11:32 |
| 单人双机 | GLM · 单人 2 号 | `r2-opus-glmflash-seat-1` | [zcode 0.17.1](recipes/modern/7970b265e1249b4864ada6fc9f47415a4ed262a537e924d6e48284d588156362.Dockerfile) | glm-5.3-flash | max | 2026-11-14 01:11:32 |
| 单人双机 | Carbon · 单人 1 号 | `r2-carbon-mimo-seat-0` | [agy 1.5.5](recipes/legacy/a5a0f38c79139726d2efeb58e8350d57b3a08677531ec3c9b25f953195dff4f1.Dockerfile) | gemini-4-carbon-high | high | 2026-11-14 01:15:22 |
| 单人双机 | Carbon · 单人 2 号 | `r2-carbon-mimo-seat-0` | [agy 1.5.5](recipes/legacy/a5a0f38c79139726d2efeb58e8350d57b3a08677531ec3c9b25f953195dff4f1.Dockerfile) | gemini-4-carbon-high | high | 2026-11-14 01:15:22 |
| 单人双机 | MiMo · 单人 1 号 | `r2-carbon-mimo-seat-1` | [opencode 2.2.7](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | mimo-v2.6-pro | default | 2026-11-14 01:15:22 |
| 单人双机 | MiMo · 单人 2 号 | `r2-carbon-mimo-seat-1` | [opencode 2.2.7](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | mimo-v2.6-pro | default | 2026-11-14 01:15:22 |
| 单人双机 | Hydrogen · 单人 1 号 | `r2-hydrogen-grok-seat-0-makeup` | [agy 1.5.5](recipes/legacy/a5a0f38c79139726d2efeb58e8350d57b3a08677531ec3c9b25f953195dff4f1.Dockerfile) | gemini-4-hydrogen-xhigh | xhigh | 2026-11-14 01:12:29 |
| 单人双机 | Hydrogen · 单人 2 号 | `r2-hydrogen-grok-seat-0-makeup` | [agy 1.5.5](recipes/legacy/a5a0f38c79139726d2efeb58e8350d57b3a08677531ec3c9b25f953195dff4f1.Dockerfile) | gemini-4-hydrogen-xhigh | xhigh | 2026-11-14 01:12:29 |
| 单人双机 | Grok · 单人 1 号 | `r2-hydrogen-grok-seat-1` | [grok 1.0.77](recipes/legacy/c4b5b030428f858c74f6fe77e0793c04d55173f459fd204dda5a0522ede245be.Dockerfile) | grok-4.7 | xhigh | 2026-11-14 01:12:29 |
| 单人双机 | Grok · 单人 2 号 | `r2-hydrogen-grok-seat-1` | [grok 1.0.77](recipes/legacy/c4b5b030428f858c74f6fe77e0793c04d55173f459fd204dda5a0522ede245be.Dockerfile) | grok-4.7 | xhigh | 2026-11-14 01:12:29 |
| 单人双机 | Kimi · 单人 1 号 | `r2-kimi-minimax-seat-0` | [kimi-code 2.5.3](recipes/modern/18352688089b8d7c8bcae5fcf4ea382dcc31a02f6da9fb9a248e0623eaf398f7.Dockerfile) | k3.1-pro | max | 2026-11-14 01:12:25 |
| 单人双机 | Kimi · 单人 2 号 | `r2-kimi-minimax-seat-0` | [kimi-code 2.5.3](recipes/modern/18352688089b8d7c8bcae5fcf4ea382dcc31a02f6da9fb9a248e0623eaf398f7.Dockerfile) | k3.1-pro | max | 2026-11-14 01:12:25 |
| 单人双机 | MiniMax · 单人 1 号 | `r2-kimi-minimax-seat-1` | [opencode 2.2.7](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | minimax-m3.1-flash | max | 2026-11-14 01:12:25 |
| 单人双机 | MiniMax · 单人 2 号 | `r2-kimi-minimax-seat-1` | [opencode 2.2.7](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | minimax-m3.1-flash | max | 2026-11-14 01:12:25 |

## 击退擂台

[轮次和参数](records/knockback.json) · [比赛成绩](../results/knockback.md) · `python -m arena.coding knockback`

| 赛段 | 选手 | 轮次 | 编程工具和版本 | 请求模型 | 强度 | 开题时间 UTC |
|---|---|---|---|---|---|---|
| 第一轮 | GPT-6 Astra | `ep1-gpt-astra-6` | [codex 0.166.0](recipes/legacy/8c3f09f5c875894c135aad0cef7004781344d5587243c931d7f36decbdc30bdf.Dockerfile) | gpt-6-astra | max | 2026-11-04 23:47:20 |
| 第一轮 | GPT-6.1 Terra | `ep1-terra` | [codex 0.166.0](recipes/legacy/8c3f09f5c875894c135aad0cef7004781344d5587243c931d7f36decbdc30bdf.Dockerfile) | gpt-6.1-terra | max | 2026-11-04 22:27:39 |
| 第一轮 | Claude Opus 5.5 | `ep1-opus` | [claude-code 2.1.317](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-opus-5-5 | max | 2026-11-04 22:17:58 |
| 第一轮 | Claude Sonnet 5.5 | `ep1-sonnet` | [claude-code 2.1.317](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-sonnet-5-5 | max | 2026-11-04 23:29:18 |
| 第一轮 | Gemini 4 Argon | `ep1-argon` | [agy 1.4.12](recipes/legacy/a5a0f38c79139726d2efeb58e8350d57b3a08677531ec3c9b25f953195dff4f1.Dockerfile) | gemini-4-argon-high | high | 2026-11-04 22:42:59 |
| 第一轮 | Kimi K3.1 Pro | `ep1-kimi-k3.1-pro` | [kimi-code 2.4.1](recipes/modern/18352688089b8d7c8bcae5fcf4ea382dcc31a02f6da9fb9a248e0623eaf398f7.Dockerfile) | k3.1-pro | max | 2026-11-04 23:24:46 |
| 第一轮 | GLM 5.3 | `ep1-glm5.3` | [zcode 0.17.1](recipes/modern/7970b265e1249b4864ada6fc9f47415a4ed262a537e924d6e48284d588156362.Dockerfile) | glm-5.3 | max | 2026-11-05 00:53:53 |
| 第一轮 | DeepSeek Flash | `ep1-ds-flash` | [dsh 0.2.1-rc.5](recipes/modern/abb7405dfbb4dea547205ba6606e46e0766cc5ad82641adacd14a973bad4d117.Dockerfile) | deepseek-flash | max | 2026-11-04 22:20:47 |
| 第一轮 | Doubao Seed Evolving | `round-202611042343` | [opencode 2.2.5](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | doubao-seed-evolving | high | 2026-11-04 23:44:36 |
| 第一轮 | Qwen 3.8 Max | `ep1-qwen-3.8-max` | [qoder 1.1.80](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | qmodel_38max | xhigh | 2026-11-04 23:31:01 |
| 第二轮 | GPT-6 Astra | `ep1-gpt-astra-6-next-resume` | [codex 0.166.0](recipes/legacy/8c3f09f5c875894c135aad0cef7004781344d5587243c931d7f36decbdc30bdf.Dockerfile) | gpt-6-astra | max | 2026-11-05 10:33:48 |
| 第二轮 | GPT-6.1 Terra | `ep1-terra-next` | [codex 0.166.0](recipes/legacy/8c3f09f5c875894c135aad0cef7004781344d5587243c931d7f36decbdc30bdf.Dockerfile) | gpt-6.1-terra | max | 2026-11-05 09:47:58 |
| 第二轮 | Claude Opus 5.5 | `ep1-opus-next-resume` | [claude-code 2.1.317](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-opus-5-5 | max | 2026-11-05 09:59:08 |
| 第二轮 | Claude Sonnet 5.5 | `ep1-sonnet-next` | [claude-code 2.1.317](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-sonnet-5-5 | max | 2026-11-05 12:00:50 |
| 第二轮 | Gemini 4 Argon | `ep1-argon-next` | [agy 1.4.12](recipes/legacy/a5a0f38c79139726d2efeb58e8350d57b3a08677531ec3c9b25f953195dff4f1.Dockerfile) | gemini-4-argon-high | high | 2026-11-05 09:48:06 |
| 第二轮 | Kimi K3.1 Pro | `ep1-kimi-k3.1-pro-next` | [kimi-code 2.4.1](recipes/modern/18352688089b8d7c8bcae5fcf4ea382dcc31a02f6da9fb9a248e0623eaf398f7.Dockerfile) | k3.1-pro | max | 2026-11-05 09:47:26 |
| 第二轮 | GLM 5.3 | `ep1-glm5.3-next` | [zcode 0.17.1](recipes/modern/7970b265e1249b4864ada6fc9f47415a4ed262a537e924d6e48284d588156362.Dockerfile) | glm-5.3 | max | 2026-11-05 12:00:39 |
| 第二轮 | DeepSeek Flash | `ep1-ds-flash-next` | [dsh 0.2.1-rc.5](recipes/modern/abb7405dfbb4dea547205ba6606e46e0766cc5ad82641adacd14a973bad4d117.Dockerfile) | deepseek-flash | max | 2026-11-05 10:33:48 |
| 第二轮 | Doubao Seed Evolving | `round-202611042343-next-resume2` | [opencode 2.2.5](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | doubao-seed-evolving | high | 2026-11-05 09:47:58 |
| 第二轮 | Qwen 3.8 Max | `ep1-qwen-3.8-max-next-2` | [qoder 1.1.80](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | qmodel_38max | xhigh | 2026-11-05 12:00:40 |

## 机器人小队

[轮次和参数](records/dungeon.json) · [比赛成绩](../results/dungeon.md) · `python -m arena.coding dungeon`

| 赛段 | 选手 | 轮次 | 编程工具和版本 | 请求模型 | 强度 | 开题时间 UTC |
|---|---|---|---|---|---|---|
| 正式赛 | GPT-6 Astra | `gpt-test-v3` | [codex 0.163.0](recipes/legacy/2a7b6f12aad4ab6c0f45c66d25542e1a866a97d4d64879b2c78c0f0f74787c5f.Dockerfile) | gpt-6-astra | ultra | 2026-10-23 10:17:28 |
| 正式赛 | GPT-6.1 Sol | `sol-6-1-v3-test` | [codex 0.164.0](recipes/legacy/2a7b6f12aad4ab6c0f45c66d25542e1a866a97d4d64879b2c78c0f0f74787c5f.Dockerfile) | gpt-6.1-sol | ultra | 2026-10-23 19:34:47 |
| 正式赛 | Gemini 4 Argon | `gemini-argon-test-v3-2` | [agy 1.4.6](recipes/legacy/adcfaa1453d2e438447244cd3231e3e98bf837bc7fe9f20d6c87260e35902070.Dockerfile) | gemini-4-argon-high | high | 2026-10-23 19:31:57 |
| 正式赛 | Claude Opus 5.5 | `claude-test-v3` | [claude-code 2.1.308](recipes/legacy/cf1628e8d2af80a4f061217862a7c2ef125b97be50c27e8f68442deee77b0c6b.Dockerfile) | claude-opus-5-5 | max | 2026-10-23 10:19:43 |
| 正式赛 | Kimi K3.1 Pro | `kimi-k3-1-test-v3` | [kimi-code 2.3.1](recipes/legacy/4366f385df1212396189855fcd8c6f51bc4d441bd86c836dc68a584010b190eb.Dockerfile) | k3.1-pro | max | 2026-10-23 19:28:52 |
| 正式赛 | DeepSeek Flash | `deepseek-test-v3` | [dsh 0.2.1-rc.2](recipes/legacy/4d9a747594c901e392ff4e6c78364d5f9297d2ed295a2cc3da63e10327e4f9fd.Dockerfile) | deepseek-flash | max | 2026-10-23 10:18:21 |
| 正式赛 | Qwen3.8-Max | `qwen-max-test-v3` | [qoder 1.1.77](recipes/legacy/22d470e14975054c3aca306c5dc91d145a38ba5ae342dd6d94d47b67c5a6bd8a.Dockerfile) | qmodel_38max | xhigh | 2026-10-23 16:18:42 |
| 正式赛 | GLM-5.3 | `glm-qoder-v3-test` | [qoder 1.1.77](recipes/legacy/22d470e14975054c3aca306c5dc91d145a38ba5ae342dd6d94d47b67c5a6bd8a.Dockerfile) | gmodel | max | 2026-10-23 17:30:55 |
| 正式赛 | MiniMax-M3.1-Flash | `minimax-m31-qoder-v3` | [qoder 1.1.78](recipes/legacy/22d470e14975054c3aca306c5dc91d145a38ba5ae342dd6d94d47b67c5a6bd8a.Dockerfile) | mmodel | max | 2026-10-23 19:46:25 |

## 全明星大乱斗

[轮次和参数](records/smash.json) · [比赛成绩](../results/smash.md) · `python -m arena.coding smash`

这 11 份交卷没有可核验的原构建文件。相同版本工具的其他来源见[同版本对照](README.md#全明星的同版本工具)。

| 赛段 | 选手 | 轮次 | 编程工具和版本 | 请求模型 | 强度 | 开题时间 UTC |
|---|---|---|---|---|---|---|
| 第二轮 | Gemini 4 Argon | `argon-1-r2-25m` | agy 1.4.12 | gemini-4-argon-high | high | 未知 |
| 第二轮 | GPT-6 Astra | `astra-6-1-r2-25m` | codex 0.167.0 | gpt-6-astra | max | 未知 |
| 第二轮 | Claude Fable 5.2 | `fable-1-r2` | claude-code 2.1.321 | claude-fable-5-2 | max | 未知 |
| 第二轮 | 豆包 Seed Evolving | `doubao-1-r2-25m` | opencode 2.2.6 | doubao-seed-evolving | high | 未知 |
| 第二轮 | DeepSeek Flash | `dsf-1-r2-25m` | dsh 0.2.1-rc.5 | deepseek-flash | max | 未知 |
| 第二轮 | GLM 5.3 | `glm-1-r2` | zcode 0.17.1 | glm-5.3 | max | 未知 |
| 第二轮 | Grok 4.7 | `grok-1-r2-25m` | grok 1.0.70 | grok-4.7 | xhigh | 未知 |
| 第二轮 | 混元 HY4 | `hy4-1-r2-25m` | opencode 2.2.6 | hy4 | high | 未知 |
| 第二轮 | Kimi K3.1 Pro | `kimi-1-r2-25m` | kimi-code 2.4.1 | k3.1-pro | max | 未知 |
| 第二轮 | Claude Opus 5.5 | `opus-1-r2` | claude-code 2.1.319 | claude-opus-5-5 | max | 未知 |
| 第二轮 | GPT-6.1 Sol | `sol-1-r2` | codex-desktop 未知 | gpt-6.1-sol | max | 未知 |

## 元素反应乱斗

[轮次和参数](records/element.json) · [比赛成绩](../results/element.md) · `python -m arena.coding element`

| 赛段 | 选手 | 轮次 | 编程工具和版本 | 请求模型 | 强度 | 开题时间 UTC |
|---|---|---|---|---|---|---|
| 第一轮 | Gemini 4 Neon | `formal-neon` | [agy 1.5.29](recipes/modern/73c0f257ca5b3335a1e13c075d8b8b7ef590bac059495ba3f85792c10200c222.Dockerfile) | gemini-4-neon-xhigh | xhigh | 2026-12-16 12:26:13 |
| 第一轮 | GPT-6.2 Sol | `formal-sol` | [codex 0.177.1](recipes/modern/31f7852630c720ffbf7d6e7be05ec3fec2e0ca4046c8cb5d43903de7e2632d39.Dockerfile) | gpt-6.2-sol | max | 2026-12-16 12:26:10 |
| 第一轮 | Claude Opus 5.5 | `formal-opus` | [claude-code 2.1.341](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-opus-5-5 | max | 2026-12-16 12:30:10 |
| 第一轮 | 豆包 Seed Evolving | `formal-doubao` | [opencode 2.5.1](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | doubao-seed-evolving | max | 2026-12-16 12:26:09 |
| 第一轮 | DeepSeek V4.1 Flash | `formal-deepseek` | [dsh 0.2.2-rc.5](recipes/modern/abb7405dfbb4dea547205ba6606e46e0766cc5ad82641adacd14a973bad4d117.Dockerfile) | deepseek-flash | max | 2026-12-16 13:15:21 |
| 第一轮 | Kimi K3.1 Pro | `formal-kimi` | [kimi-code 2.10.0](recipes/modern/18352688089b8d7c8bcae5fcf4ea382dcc31a02f6da9fb9a248e0623eaf398f7.Dockerfile) | kimi-k3.1-pro | max | 2026-12-16 13:10:50 |
| 第一轮 | Qwen 4 Max | `formal-qwen` | [qoder 1.1.110](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | Qwen4-Max | xhigh | 2026-12-16 13:24:19 |
| 第一轮 | GLM 5.4 | `formal-glm` | [zcode 0.18.4](recipes/modern/7970b265e1249b4864ada6fc9f47415a4ed262a537e924d6e48284d588156362.Dockerfile) | glm-5.4 | max | 2026-12-16 13:25:42 |
| 第一轮 | GPT-6.3 Astra | `formal-astra` | [codex 0.177.1](recipes/modern/31f7852630c720ffbf7d6e7be05ec3fec2e0ca4046c8cb5d43903de7e2632d39.Dockerfile) | gpt-6.3-astra | max | 2026-12-16 14:05:39 |
| 第一轮 | Claude Fable 5.2 | `formal-fable` | [claude-code 2.1.341](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-fable-5-2 | max | 2026-12-16 13:56:13 |
| 第一轮 | MiniMax M4 | `formal-minimax` | [qoder 1.1.110](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | MiniMax-M4 | max | 2026-12-16 14:07:35 |
| 第一轮 | Step 5 | `formal-step` | [opencode 2.5.1](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | step-5 | max | 2026-12-16 13:57:22 |
| 第二轮 | Gemini 4 Neon | `formal2-neon` | [agy 1.5.29](recipes/modern/73c0f257ca5b3335a1e13c075d8b8b7ef590bac059495ba3f85792c10200c222.Dockerfile) | gemini-4-neon-xhigh | xhigh | 2026-12-16 19:37:39 |
| 第二轮 | GPT-6.2 Sol | `formal2-sol` | [codex 0.177.1](recipes/modern/31f7852630c720ffbf7d6e7be05ec3fec2e0ca4046c8cb5d43903de7e2632d39.Dockerfile) | gpt-6.2-sol | max | 2026-12-16 19:37:36 |
| 第二轮 | Claude Opus 5.5 | `formal2-opus` | [claude-code 2.1.341](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-opus-5-5 | max | 2026-12-16 19:54:05 |
| 第二轮 | 豆包 Seed Evolving | `formal2-doubao` | [opencode 2.5.1](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | doubao-seed-evolving | max | 2026-12-16 20:36:27 |
| 第二轮 | DeepSeek V4.1 Flash | `formal2-deepseek` | [dsh 0.2.2-rc.5](recipes/modern/abb7405dfbb4dea547205ba6606e46e0766cc5ad82641adacd14a973bad4d117.Dockerfile) | deepseek-flash | max | 2026-12-16 20:40:46 |
| 第二轮 | Kimi K3.1 Pro | `formal2f-kimi` | [kimi-code 2.10.0](recipes/modern/18352688089b8d7c8bcae5fcf4ea382dcc31a02f6da9fb9a248e0623eaf398f7.Dockerfile) | kimi-k3.1-pro | max | 2026-12-16 20:39:08 |
| 第二轮 | Qwen 4 Max | `formal2-qwen` | [qoder 1.1.110](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | Qwen4-Max | xhigh | 2026-12-16 20:34:29 |
| 第二轮 | GLM 5.4 | `formal2d-glm` | [zcode 0.18.4](recipes/modern/7970b265e1249b4864ada6fc9f47415a4ed262a537e924d6e48284d588156362.Dockerfile) | glm-5.4 | max | 2026-12-16 21:08:35 |
| 第二轮 | GPT-6.3 Astra | `formal2-astra` | [codex 0.177.1](recipes/modern/31f7852630c720ffbf7d6e7be05ec3fec2e0ca4046c8cb5d43903de7e2632d39.Dockerfile) | gpt-6.3-astra | max | 2026-12-16 19:37:37 |
| 第二轮 | Claude Fable 5.2 | `formal2-fable` | [claude-code 2.1.341](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-fable-5-2 | max | 2026-12-16 20:40:19 |
| 第二轮 | MiniMax M4 | `formal2-minimax` | [qoder 1.1.110](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | MiniMax-M4 | max | 2026-12-16 19:37:49 |
| 第二轮 | Step 5 | `formal2l-step` | [opencode 2.5.1](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | stepfun/step-5 | max | 2026-12-16 21:15:31 |
| Helium 增补（不排名） | Gemini 4 Helium | `formal-helium` | [agy 1.5.29](recipes/modern/73c0f257ca5b3335a1e13c075d8b8b7ef590bac059495ba3f85792c10200c222.Dockerfile) | gemini-helium-xhigh | xhigh | 2026-12-19 13:52:35 |
| Claude Opus 5.6 增补（不排名） | Claude Opus 5.6 | `ep1-opus56` | [claude-code 2.1.355](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-opus-5-6 | max | 2026-12-22 09:37:23 |

## 元素反应乱斗团队赛

[轮次和参数](records/element-teams.json) · [比赛成绩](../results/element-teams.md) · `python -m arena.coding element-teams`

红队在淘汰赛前、绿队在决赛前各中断过一次，下表列接着写到交卷的那一段，前一段的编号见 JSON 的 `coding_round_ids`。

| 赛段 | 选手 | 轮次 | 编程工具和版本 | 请求模型 | 强度 | 开题时间 UTC |
|---|---|---|---|---|---|---|
| 淘汰赛 | Gemini 4 Neon | `blue-5-1-neon` | [agy 1.5.29](recipes/modern/73c0f257ca5b3335a1e13c075d8b8b7ef590bac059495ba3f85792c10200c222.Dockerfile) | gemini-4-neon-xhigh | xhigh | 2026-12-23 05:51:00 |
| 淘汰赛 | MiniMax M4 | `blue-5-2-minimax` | [qoder 1.1.110](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | MiniMax-M4 | max | 2026-12-23 05:51:00 |
| 淘汰赛 | GLM 5.4 | `blue-5-3-glm` | [zcode 0.18.4](recipes/modern/7970b265e1249b4864ada6fc9f47415a4ed262a537e924d6e48284d588156362.Dockerfile) | glm-5.4 | max | 2026-12-23 05:51:00 |
| 淘汰赛 | Claude Fable 5.2 | `red-3-r2-1-fable` | [claude-code 2.1.355](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-fable-5-2 | max | 2026-12-23 06:49:03 |
| 淘汰赛 | Kimi K3.1 Pro | `red-3-r2-2-kimi` | [kimi-code 2.10.0](recipes/modern/18352688089b8d7c8bcae5fcf4ea382dcc31a02f6da9fb9a248e0623eaf398f7.Dockerfile) | kimi-k3.1-pro | max | 2026-12-23 06:49:03 |
| 淘汰赛 | DeepSeek V4.1 Flash | `red-3-r2-3-deepseek` | [dsh 0.2.2-rc.5](recipes/modern/abb7405dfbb4dea547205ba6606e46e0766cc5ad82641adacd14a973bad4d117.Dockerfile) | deepseek-flash | max | 2026-12-23 06:49:03 |
| 淘汰赛 | GPT-6.2 Sol | `yellow-5-1-sol` | [codex 0.177.1](recipes/modern/31f7852630c720ffbf7d6e7be05ec3fec2e0ca4046c8cb5d43903de7e2632d39.Dockerfile) | gpt-6.2-sol | max | 2026-12-23 04:31:02 |
| 淘汰赛 | Step 5 | `yellow-5-2-step` | [qoder 1.1.110](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | Step-5 | max | 2026-12-23 04:31:02 |
| 淘汰赛 | Claude Opus 5.5 | `yellow-5-3-opus` | [claude-code 2.1.355](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-opus-5-5 | max | 2026-12-23 04:31:02 |
| 淘汰赛 | GPT-6.3 Astra | `green-3-1-astra` | [codex 0.177.1](recipes/modern/31f7852630c720ffbf7d6e7be05ec3fec2e0ca4046c8cb5d43903de7e2632d39.Dockerfile) | gpt-6.3-astra | max | 2026-12-23 05:50:59 |
| 淘汰赛 | Qwen 4 Max | `green-3-2-qwen` | [qoder 1.1.110](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | Qwen4-Max | xhigh | 2026-12-23 05:50:59 |
| 淘汰赛 | 豆包 Seed Evolving | `green-3-3-doubao` | [opencode 2.5.1](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | doubao-seed-evolving | max | 2026-12-23 05:50:59 |
| 决赛 | GPT-6.2 Sol | `yellow-final-1-sol` | [codex 0.177.1](recipes/modern/31f7852630c720ffbf7d6e7be05ec3fec2e0ca4046c8cb5d43903de7e2632d39.Dockerfile) | gpt-6.2-sol | max | 2026-12-23 21:59:38 |
| 决赛 | Step 5 | `yellow-final-2-step` | [qoder 1.1.110](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | Step-5 | max | 2026-12-23 21:59:38 |
| 决赛 | Claude Opus 5.5 | `yellow-final-3-opus` | [claude-code 2.1.355](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-opus-5-5 | max | 2026-12-23 21:59:38 |
| 决赛 | GPT-6.3 Astra | `green-final-r2-1-astra` | [codex 0.177.1](recipes/modern/31f7852630c720ffbf7d6e7be05ec3fec2e0ca4046c8cb5d43903de7e2632d39.Dockerfile) | gpt-6.3-astra | max | 2026-12-23 20:42:26 |
| 决赛 | Qwen 4 Max | `green-final-r2-2-qwen` | [qoder 1.1.110](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | Qwen4-Max | xhigh | 2026-12-23 20:42:26 |
| 决赛 | 豆包 Seed Evolving | `green-final-r2-3-doubao` | [opencode 2.5.1](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | doubao-seed-evolving | max | 2026-12-23 20:42:26 |

## 基地攻防

[轮次和参数](records/siege.json) · [比赛成绩](../results/siege.md) · `python -m arena.coding siege`

派兵接着写程序那一轮的对话和容器做，这时程序和基地已经封存。DeepSeek 的工具没有报告实际型号，按接口日期判断为 1214。Kimi 派兵时重启过一次，表里是重启后的轮次。

| 赛段 | 选手 | 轮次 | 编程工具和版本 | 请求模型 | 强度 | 开题时间 UTC |
|---|---|---|---|---|---|---|
| 写程序 | GPT-6.3 Astra | `s022-1227-a-codex` | [codex 0.177.1](recipes/modern/31f7852630c720ffbf7d6e7be05ec3fec2e0ca4046c8cb5d43903de7e2632d39.Dockerfile) | gpt-6.3-astra | max | 2026-12-27 21:32:22 |
| 写程序 | Claude Opus 5.6 | `s022-1227-a-opus` | [claude-code 2.1.355](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-opus-5-6 | max | 2026-12-27 21:32:22 |
| 写程序 | Gemini 4 Neon | `s022-1228-b-neon` | [agy 1.5.29](recipes/modern/73c0f257ca5b3335a1e13c075d8b8b7ef590bac059495ba3f85792c10200c222.Dockerfile) | gemini-4-neon-xhigh | xhigh | 2026-12-28 10:52:41 |
| 写程序 | GPT-6.2 Sol | `s022-1227-a-sol` | [codex 0.177.1](recipes/modern/31f7852630c720ffbf7d6e7be05ec3fec2e0ca4046c8cb5d43903de7e2632d39.Dockerfile) | gpt-6.2-sol | max | 2026-12-27 21:32:22 |
| 写程序 | Claude Sonnet 5.6 | `s022-1228-b-sonnet` | [claude-code 2.1.355](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-sonnet-5-6 | max | 2026-12-28 10:52:41 |
| 写程序 | Gemini 4 Helium | `s022-1227-a-agy` | [agy 1.5.29](recipes/modern/73c0f257ca5b3335a1e13c075d8b8b7ef590bac059495ba3f85792c10200c222.Dockerfile) | gemini-helium-xhigh | xhigh | 2026-12-27 21:32:22 |
| 写程序 | Kimi K3.2 Flash | `s022-1228-b-kimi` | [kimi-code 2.10.0](recipes/modern/18352688089b8d7c8bcae5fcf4ea382dcc31a02f6da9fb9a248e0623eaf398f7.Dockerfile) | moonshotai/kimi-k3.2-flash | max | 2026-12-28 10:52:41 |
| 写程序 | DeepSeek V4.1 Flash 1214 | `s022-1227-a-dsh` | [dsh 0.2.2-rc.5](recipes/modern/abb7405dfbb4dea547205ba6606e46e0766cc5ad82641adacd14a973bad4d117.Dockerfile) | deepseek-flash | max | 2026-12-27 21:32:22 |
| 写程序 | MiniMax M4 | `s022-1228-b-m4` | [qoder 1.1.110](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | MiniMax-M4 | max | 2026-12-28 10:52:41 |
| 写程序 | 豆包 Seed Evolving | `s022-1228-b-seed` | [opencode 2.5.1](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | doubao-seed-evolving | max | 2026-12-28 10:52:41 |
| 派兵 | GPT-6.3 Astra | `s022-1227-a-codex-deploy` | [codex 0.177.1](recipes/modern/31f7852630c720ffbf7d6e7be05ec3fec2e0ca4046c8cb5d43903de7e2632d39.Dockerfile) | gpt-6.3-astra | max | 2026-12-28 12:20:25 |
| 派兵 | Claude Opus 5.6 | `s022-1227-a-opus-deploy` | [claude-code 2.1.355](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-opus-5-6 | max | 2026-12-28 12:20:25 |
| 派兵 | Gemini 4 Neon | `s022-1228-b-neon-deploy` | [agy 1.5.29](recipes/modern/73c0f257ca5b3335a1e13c075d8b8b7ef590bac059495ba3f85792c10200c222.Dockerfile) | gemini-4-neon-xhigh | xhigh | 2026-12-28 14:33:12 |
| 派兵 | GPT-6.2 Sol | `s022-1227-a-sol-deploy` | [codex 0.177.1](recipes/modern/31f7852630c720ffbf7d6e7be05ec3fec2e0ca4046c8cb5d43903de7e2632d39.Dockerfile) | gpt-6.2-sol | max | 2026-12-28 12:20:25 |
| 派兵 | Claude Sonnet 5.6 | `s022-1228-b-sonnet-deploy` | [claude-code 2.1.355](recipes/modern/d96deb7766f2b3c13922f3f7f56bca7bbf6ffb601068c3d0e8591aedc48c762f.Dockerfile) | claude-sonnet-5-6 | max | 2026-12-28 14:33:12 |
| 派兵 | Gemini 4 Helium | `s022-1227-a-agy-deploy` | [agy 1.5.29](recipes/modern/73c0f257ca5b3335a1e13c075d8b8b7ef590bac059495ba3f85792c10200c222.Dockerfile) | gemini-helium-xhigh | xhigh | 2026-12-28 16:21:57 |
| 派兵 | Kimi K3.2 Flash | `s022-1228-b-kimi-deploy-r1` | [kimi-code 2.10.0](recipes/modern/18352688089b8d7c8bcae5fcf4ea382dcc31a02f6da9fb9a248e0623eaf398f7.Dockerfile) | moonshotai/kimi-k3.2-flash | max | 2026-12-28 16:34:19 |
| 派兵 | DeepSeek V4.1 Flash 1214 | `s022-1227-a-dsh-deploy` | [dsh 0.2.2-rc.5](recipes/modern/abb7405dfbb4dea547205ba6606e46e0766cc5ad82641adacd14a973bad4d117.Dockerfile) | deepseek-flash | max | 2026-12-28 12:20:25 |
| 派兵 | MiniMax M4 | `s022-1228-b-m4-deploy` | [qoder 1.1.110](recipes/modern/4f8fb5c2e0b62c6b3957ed1b089047bb66ea444971551c74dbdfdfffbd23f481.Dockerfile) | MiniMax-M4 | max | 2026-12-28 16:25:55 |
| 派兵 | 豆包 Seed Evolving | `s022-1228-b-seed-deploy` | [opencode 2.5.1](recipes/modern/3b487798b657d1fba6886a269fb5290d37d2f084358daac2f4c5776c45b87250.Dockerfile) | doubao-seed-evolving | max | 2026-12-28 13:12:50 |
