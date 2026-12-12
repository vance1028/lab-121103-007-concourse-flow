# 站厅桌面演练的客流分流与换乘窗口

本地离线的合成台架资料与独立数学参考。`protocol.md` 给出物理契约，`samples`
提供两组参考和观测来件。需要 Clang C++17（试验用 Clang 14.0.6）及地址检查运行库。

**这是培训用的虚构站厅演练台架，不能用于真实站厅控制。** 模型域、到达率、出口
上限与等候区时段都是合成的，未对任何真实车站标定；输出的数字不得用于设置隔栏、
开关门或引导真实人群。详见 `docs/BENCH.md`。

原始夹具：

- `sh run.sh reference normal` / `sh run.sh reference boundary`
  核对 201 点均匀解析来件；
- `sh run.sh inputs normal` / `sh run.sh inputs boundary`
  检查台架输入区间；
- `sh run.sh asan` 在 ASan 下复跑夹具与完整台架。

两批分流与引导方案台架：

- `sh run.sh evidence boundary` — 用观测区间收窄可行入口配比；
- `sh run.sh simulate normal` — 三种引导方案的分批交付人数、等待与末尾清点；
- `sh run.sh ledger boundary` — 按演练主持时钟重放承诺台账；
- `sh run.sh compare` — 256×192、300 时点的两批分流对比；
- `sh run.sh shock` — 一维波前误差在三档网格上的对照；
- `sh run.sh test` — 规则单元检查；
- `sh run.sh selfcheck` — 硬性验收门（守恒、非负、资源、波前），失败即非零退出。

设计与安全边界见 `docs/BENCH.md`。
