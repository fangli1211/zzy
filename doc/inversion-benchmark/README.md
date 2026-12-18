# 反演对比基准成果（GeoDevKit BLI vs Jason Workbench）

本目录保存 OpendTect + GeoDevKit 自研反演与 Jason Workbench 商业软件的实测对比成果，
作为算法加强前的基线快照。数据来自 101_training_data 的 NorthSea、Alba_ava、Amberjack_Block109。

## 文件清单

| 文件 | 内容 |
|---|---|
| `Amberjack_双边实测对比_OpendTect_vs_Jason.html` | 同一套 Amberjack 数据双边实测对比主报告 |
| `NorthSea_反演对比_OpendTect_vs_Jason_功能与结果.html` | NorthSea 功能与结果对比、共跑数据盘点 |
| `Alba_ava_反演成果评估_OpendTect_vs_Jason.html` | Alba_ava Jason 原生叠前 AVA 成果评估 |
| `OpendTect_GeoDevKit_反演操作手册.html` | 插件反演操作手册（12 章） |
| `amberjack_bli/` | OpendTect + GeoDevKit BLI 在 Amberjack 上的实测结果与质控图 |
| `jason_amberjack_3d_impedance.png` | Jason 3D View 加载原生反演阻抗体的证据图 |
| `jason_amberjack_data_registry.png` | Jason 数据注册列表证据图 |

## 关键量化结论（Amberjack，同一套数据）

两边阻抗均值差约 3 倍，源于单位口径不同，而非算法结果差异：

- 自研 BLI：AI mean **14,967,873**（m/s 基准）
- Jason CSSI：AI mean **4,826,256**，体元数据明确标注单位 `g/cc*ft/s`
- Jason × 3.28084（ft→m）= 15,834,175，与自研仅差 **5.5%**

质量指标：

| 指标 | 自研 BLI | Jason CSSI |
|---|---|---|
| 井点 AI 相关 | 0.860（802 点，RMSE 7.9%） | 5 口井 QC |
| 逐道波形相关 | 0.807 | — |
| 残差下降 | 残差 RMS 占地震 69.8% | std 3.07→0.66，降 78.4% |
| 阻抗相对波动 | 扰动 4.18% | CV 9.1% |

方法本质：Jason 用约束稀疏脉冲（CSSI / InverTrace-Plus，L1 稀疏），
自研用贝叶斯线性反演（BLI，L2 高斯先验），后者天然偏平滑。

## 边界说明

Jason 侧本轮未从原始 SEG-Y 完整重跑（数据包缺原生 `Stack_0-40.mod` 与 `wavelet.mtr`，
GUI SEG-Y 导入未生成可用体），而是加载验证了 Jason 原生 CSSI 成果体。
因此结论限定为"自研 BLI 重算 vs Jason 原生 CSSI 成果验证"，不做逐样点等值对照。

## 后续加强路线（算法加强前基线）

- **P0 调参数（零改代码）**：`OD_GEODEVKIT_INV_AISTD` 2e5→1.5e6、CORRDIST 6→15、
  NOISEPCT 20→12，把阻抗 CV 从 4.18% 拉到 8–9%，逼近 Jason 高频保真度。
- **P1 提标定**：当前井震标定相关仅 0.317、合成只解释 44% 地震能量，
  改进子波估计（WLEN/MAXLAG/NITER/DAMP/SMOOTH），目标相关 0.7+。
- **P2 补算法**：用现有 FISTA 实现 L1 稀疏反射系数反演对标 CSSI，加多道横向约束与分频反演。
- **P3 强工程**：批量井自动 QC、低频模型自动建模、成果一键出图。
