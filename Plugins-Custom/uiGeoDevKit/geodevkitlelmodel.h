#ifndef geodevkitlelmodel_h
#define geodevkitlelmodel_h
/*+
________________________________________________________________________

 层状速度模型数据结构 —— 供“画图建模”对话框与正演模块共用。

 模型 = 若干水平层，每层一个常速度 + 一个独立密度；层界面用长度 nx
 的折线描述，允许阶梯状（相邻列深度不同）。断层作为独立对象叠加：
 断层面可倾斜，深度 row 处的断层列 = col_ + tan(dip_)*row；
 该行中断层面右侧的层整体垂直平移 throw_ 行。震源按 Fomo.jl 的
 sx/sz 约定保存为网格索引列表。栅格化按行主序 vp[j*nx+i]，
 与 Fomo / 自定义 f32 模型完全一致的布局。
________________________________________________________________________
-*/

#include "uigeodevkitmod.h"

#include <QColor>
#include <QString>
#include <QVector>

#include <vector>

namespace GeoDevLel
{
    /*! 参考图色标：2000 黄 → 2500 绿 → 3000 蓝 → 3500 紫 */
    QColor speedColor( float vel );

    /*! 单个层：P 速度 + S 速度 + 密度 + 未错断的基础界面折线（行号，浮点） */
    struct Layer
    {
	QString		name_;
	float		vel_		= 2000.f;   // Vp, m/s
	float		vs_		= 1150.f;   // Vs, m/s（弹性波正演用）
	float		rho_		= 2000.f;   // kg/m³，独立定义（默认 Gardner）
	QColor		color_;
	/*! 未错断的基础底界面，长度 = nx；值 = 行号 [0,nz]。最后一层不需要。 */
	QVector<float>	bottom_;

	Layer() = default;
	/*! r<0 时按 Gardner 近似由速度推算密度；s<0 时按 Vp/1.73 推算 Vs */
	Layer( const QString& nm, float v, const QColor& c,
	      float r=-1.f, float s=-1.f )
	    : name_(nm), vel_(v), color_(c)
	{
	    rho_ = r<0.f ? (1000.f+0.32f*v) : r;
	    vs_ = s<0.f ? v/1.73f : s;
	}
    };

    /*! 断层：出露列 + 断距 + 倾角。深度 row 处断层面列 =
	col_ + tan(dip_)*row；dip_=0 为直立，正值向右倾。
	断层面右侧（下降盘）所有层垂直平移 throw_ 行。 */
    struct Fault
    {
	QString	name_		= QStringLiteral("断层");
	int	col_		= 60;      // 顶部出露列 [1,nx-1]
	float	throw_		= 10.f;    // 断距（行），正=右盘下降
	float	dip_		= 0.f;     // 倾角（度），0=直立，正=向右倾
	bool	enabled_	= true;

	Fault() = default;
	Fault( const QString& nm, int c, float t, float d=0.f )
	    : name_(nm), col_(c), throw_(t), dip_(d) {}
    };

    /*! 震源点：列、行均为 0 基网格索引，导出 Fomo 时 +1 转为 Julia 索引。 */
    struct Source
    {
	int	col_		= 60;
	int	row_		= 2;
	bool	enabled_	= true;

	Source() = default;
	Source( int c, int r ) : col_(c), row_(r) {}
    };

    /*! 完整层状速度 + 密度 + 断层模型 */
    class Model
    {
    public:
	int			nx_		= 120;
	int			nz_		= 100;
	double			dx_		= 10.0;   // m/列
	double			dz_		= 9.0;    // m/行（仅绘图坐标用）

	QVector<Layer>		layers_;  // 自上而下，至少 1 层
	QVector<Fault>		faults_;  // 断层列表（可空）
	QVector<Source>		sources_; // 震源位置列表（Fomo sx/sz）

	/*! 复位为单层均匀模型 v=2000 */
	void			reset( int nx, int nz, float v=2000.f );
	/*! 把某层基础界面设成水平（行号 row） */
	void			flatten( int layeridx, float row );

	/*! 深度 row 处第 idx 条断层的列位置（可倾斜） */
	float			faultPlaneCol( int idx, float row ) const;
	/*! 某列某深度的累计断距偏移（行）；栅格化与画布共用 */
	float			offsetAt( int col, float row ) const;
	/*! 兼容旧接口：取模型中部深度的逐列偏移 */
	QVector<float>		columnOffsets() const;
	/*! 第 k 层界面在第 i 列的错断后显示行（画布/交互用） */
	float			boundaryRow( int k, int i ) const;
	/*! 某列未错断的基础界面（已保证单调），长度 = 层数 */
	QVector<float>		columnBoundaries( int col ) const;

	/*! 栅格化为行主序的 vp 数组，长度 nx*nz（含断层错断） */
	std::vector<float>	grid() const;
	/*! 按每层独立 Vs 栅格化，长度 nx*nz（含断层错断），供弹性波正演 */
	std::vector<float>	shear() const;
	/*! 按每层独立密度栅格化，长度 nx*nz（含断层错断） */
	std::vector<float>	density() const;
	/*! 写 vp / rho 两个 f32 文件 */
	bool			writeF32( const QString& vpf, const QString& rhof,
					  QString* err=nullptr ) const;
	/*! 写出 Fomo.jl 可直接复制的 sx/sz 定义（Julia 1 基索引） */
	bool			writeFomoSources( const QString& fn,
					  QString* err=nullptr ) const;
	/*! 从行主序 vp 数组反算分层（逐列检测界面），用于反向编辑 */
	bool			fromGrid( const std::vector<float>& vp, int nx, int nz,
					  int nlayers, QString* err=nullptr );
	/*! 生成默认 9 层示例（含两条断层，近似参考图的错断） */
	void			makeExample();

	/*! 按 Gardner 近似由各层速度重算所有层密度 */
	void			recalcDensityGardner();
	/*! 按 Vp/ratio 重算所有层 Vs */
	void			recalcShear( float ratio=1.73f );

	/*! 断层增删改 */
	int			addFaultAt( int col, float thr, float dip=0.f );
	void			removeFault( int idx );
	void			setFault( int idx, int col, float thr, float dip );

	/*! 震源增删改与等间距排布 */
	int			addSource( int col, int row );
	void			removeSource( int idx );
	void			setSource( int idx, int col, int row );
	void			setSourcesUniform( int count, int col0, int col1, int row );
	QVector<int>		sourceCols() const;
	QVector<int>		sourceRows() const;

	/*! 撤销/重做：对 layers_、faults_ 与 sources_ 一起做快照 */
	void			pushUndo();
	bool			undo();
	bool			redo();
	bool			canUndo() const { return !undostack_.isEmpty(); }
	bool			canRedo() const { return !redostack_.isEmpty(); }

    private:
	struct Snapshot
	{
	    QVector<Layer>	layers_;
	    QVector<Fault>	faults_;
	    QVector<Source>	sources_;
	};

	/*! 每个采样点归属的层号，长度 nx*nz（vp/density 共用同一判定） */
	std::vector<int>	layerMap() const;

	QVector<Snapshot>	undostack_;
	QVector<Snapshot>	redostack_;
    };
}

#endif
