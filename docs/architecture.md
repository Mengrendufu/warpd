# warpd 架构记录

只记录**已确定**的决策。未定项单列在末尾。

## 分层

| 层 | 目录 | 职责 |
|---|---|---|
| core | `3rd_party/sm_sst`（submodule） | SST 内核 + win32 端口 |
| — | `3rd_party/sm_hsm`（submodule） | 层次状态机 |
| ports | `ports/` | 本项目拥有的移植头 |
| bsp | `bsp/` | 板级支持：`SST_Kernel_*` 钩子、周期节拍、平台输入 |
| application | `application/` | 应用逻辑 |

**平台差异（按键钩子、高精度定时器）一律放 bsp 层。**

## 活动对象

**只有一个 AO：`ControlBroker`。**

它承担：

- `inactive` / `active` 大回环的状态机
- 后续所有模式的调度

只有一个，理由是顺序语义：按键和 tick 共同决定光标轨迹
（`v × dt` 的积分），拆成两个 AO 就把一条时间线切成两条，
反而要处理乱序。

## 大回环

| 状态 | 按键处理 |
|---|---|
| inactive | 只吞**激活键集合**，其余放行 |
| active | **全部吞** |

时序约束：

- `inactive → active` 的翻转**必须发生在钩子回调内**——钩子自己置位，再 post 事件给 AO。否则激活键之后立刻到达的按键会漏给前台程序。
- `active → inactive` 由 AO 决定，几微秒延迟无影响。

共享面（钩子线程读 / AO 写）：

- `active` 布尔
- 激活键集合

钩子**不需要**知道退出键。

## 已落地

| 组件 | 位置 | 状态 |
|---|---|---|
| 高精度 tick | `bsp/bsp.c` 的 `tick_thread()` | 实测 1000 ticks：avg 10.25 ms / min 9.99 / max 13.13 |
| blinky demo | `application/blinky/` | HSM + TimeEvt，验证 tick 与 AO 链路；不是功能 |
| 构建 | `build.sh` + `CMakeLists.txt` | 镜像到 `%TEMP%`，CMake/Ninja，增量可用 |

## 已回退：按键拦截（结论保留）

曾在 `bsp/bsp_input_win32.c` 实现并实测通过，后按“只有 blinky 的形态”撤回。
重做时以下结论可直接沿用，不必重新试：

- LL 钩子必须装在**有消息泵的线程内部**，不是从外面调用 `SetWindowsHookEx`。
- `LLKHF_INJECTED` 过滤是防自激的唯一闸门：关掉时能收到 `SendInput` 注入键，开启后忽略。**必须一开始就有**。
- 事件负载需要自定义结构 + 事件池：`SST_EVT_POOL_NUM 1`，512 字节 / 8 字节块 = 64 块，与 64 深队列匹配。
- 信号空间用 `BSP_KEY_SIG = 0x0100`，避开从 `APPLICATION_PUB_SIG_MAX` 向上生长的应用私有区间。
- 修饰键用 `GetKeyState` 每事件采样；Ctrl / Shift / Alt 实测分别得到 `0x2` / `0x1` / `0x4`。
- 修饰键自身的 keydown 事件 `mods=0`（`GetKeyState` 此时尚未置位），与原版一致。

## 测试用到的结论

| 项 | 数据 |
|---|---|
| `Sleep(10)` in idle | avg 15.799 ms / max 20.335 ms（受 ~15.6 ms 系统粒度钳制） |
| `CreateWaitableTimerExW(HIGH_RESOLUTION)` | avg 10.246 ms / max 10.567 ms |
| 运行时实测 tick | avg 10.25 ms，99.5% < 12 ms，最坏 13.13 ms |

## 待定

- 吞键共享面的具体机制（原子快照 / 其它）
- bsp 线程形态：合并为一条平台事件循环（`MsgWaitForMultipleObjects` 同时等定时器与窗口消息），还是保持 tick 单独一条
- 覆盖层：整屏黑底是否必须
- 系统光标隐藏 vs 自绘光标
- 模式之间是否允许直接跳转
- 配置格式与存储位置
