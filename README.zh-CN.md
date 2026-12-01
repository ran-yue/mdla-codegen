# MDLA Codegen

[English](README.md)

MDLA Codegen 研究怎样为联发科 MDLA 生成可执行的设备程序。从一个静态权重 FP16 矩阵投影开始，可以一路看到 4,096 行的计算怎样拆成四条命令流、临时缓冲如何分配、地址怎样链接，以及安卓真机最终算出了什么。两个例子都提供可运行的 Python 源码。

目前验证的目标是 **MT6989**（天玑 9300+，Redmi K70 至尊版），系统为 Android 14，Neuron Adapter 版本为 7.3.2。AOT40 的四流程序由普通 Android 应用通过系统 Adapter 加载，SELinux 处于 enforcing。已验证布局的设备命令在主机生成，程序装载和执行由手机上的联发科运行时完成。

## 从这里开始

使用 Python 3.10 或更高版本。离线示例只需要标准库，测试输入随仓库提供。

```sh
python examples/static-projection/demo.py
python codegen/demo.py
python verify.py
```

第一条命令在内存中生成两份完整的静态投影程序，核对上机版本的摘要。第二条使用合成容器演示四流链接，检查指令布局和重定位。第三条还会核对封存的真机回读、GELU 舍入及权重放置。自备原始权重缓存时，可以按[链接器说明](codegen/README.md)重新生成真机使用的 GH 四流程序。

## 真机做到了什么

| 实验 | 实际结果 | 源码与证据 |
| --- | --- | --- |
| 自编译静态 FP16 投影 | 合成输入的每行只有一个 ±1 非零项，因而可以直接从权重矩阵独立推算输出。两种配置生成的完整设备程序均与原始真机版本逐字节相同。 | [生成器与独立数值对照](examples/static-projection/README.md) |
| 单流改为四流 | 外部门控输入的 GH 尾图在同一进程交错跑六对，计算中位数从 **33.20 降至 15.47 ms，提速 2.15 倍**。两组能区分行块的输入，单流与四流都逐字节吻合金标。 | [原始计时与回读](evidence/aot40/README.md) |
| 精确 GELU 全程在 MDLA | 三层标准量化卷积按位实现有限 FP16 的 GELU。两种排列各覆盖全部 63,488 种有限位型，均逐位通过。完整 GH GEGLU 用六次设备提交完成，两组最终张量逐位吻合。整块权重进 L1 后，一组独立八轮的整层中位数为 **191.41 ms**。 | [算法、Android 源码与复核方法](experiments/README.md) |
| 四核使用片上权重 | 3,276,800 字节的下投影权重进入共享 L1。12 对交错实测中，尾段中位数从 **38.40 降至 28.77 ms**。另一个两分块版本把权重放在两个 L1 地址，先填完两块，再分别使用。 | [内存图与逐核记录](experiments/evidence/) |

精确 GELU 的三层卷积由 Adapter 编译。当前自主指令编码和链接覆盖上面的投影程序族。表中各项计时对应不同的计算区间。双槽交替重填，以及 DMA 搬运与有效卷积的重叠，仍待取得能区分时间区间的硬件证据。

## 深入阅读

- [静态投影](examples/static-projection/README.md)展示从动态权重到静态权重的变换、布局、绑定及独立输出对照。
- [四流链接器](codegen/README.md)包含字段编码、分流后的独立临时区域、共享权重及地址重定位。
- [完整 GEGLU 与内存实验](experiments/README.md)提供精确 GELU 参数生成、真机探针和 L1 对照实验。
- [研发记录](docs/RESEARCH.zh-CN.md)保留了关键版本的验证边界，也记录了拆分后变慢的方案。

发布前又从这份源码重编 Android 工具，在同一台手机上复跑了四流尾图、独立 GELU 和完整 GH。单流和四流尾图这次测得 33.86 和 16.37 ms，整块 L1 的完整 GH 八轮中位数为 167.69 ms。三项实验共八份回读张量，逐字节吻合封存结果。[本次真机复测与原始日志](evidence/release-replay/README.md)

相关项目覆盖了不同层面。[npu-ops](https://github.com/dr3334/npu-ops) 研究 MT6897 的 NPU 提交路径，[KAtorch](https://github.com/KiraAnon/katorch) 提供面向 PyTorch 的编译与运行栈，联发科公开了自己的[开发工具链文档](https://developer.mediatek.com/ai/64254ccbf55b040d6989a99a.html)。

## 许可证

版权所有 © 2026 MDLA Codegen 贡献者。项目的原创代码和文档采用 [Apache License 2.0](LICENSE)。单独提供的联发科运行时、固件及模型权重遵循各自的许可条款。
