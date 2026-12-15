#ifndef geodevkitlelmodel3d_h
#define geodevkitlelmodel3d_h
/*+
________________________________________________________________________

 三维层状速度模型数据结构 —— 供“三维画图建模”对话框与 Fomo 3D 正演共用。

 模型 = 若干层，每层常 Vp + Vs + 密度；每个 (x,y) 柱的层界面用一个
 深度行号描述（可沿 X/Y 倾斜或手工切片绘制）。断层为三维平面断层：
 走向由顶列 col_、走向角 strike_、倾角 dip_ 定义，断层面右/下降盘
 整体垂直平移 throw_ 行。震源用网格索引 (sx, sy, sz) 列表保存。

 栅格化布局：长度 nx*ny*nz，x 变化最快、其次 y、最后 z，
 即 index = (z*ny + y)*nx + x，与 Julia reshape(nx,ny,nz) 一致。
________________________________________________________________________
-*/

#include "uigeodevkitmod.h"
#include "geodevkitlelmodel.h"

#include <QColor>
#include <QString>
#include <QVector>

#include <vector>

namespace GeoDevLel3D
{
    /*! 单个层：P 速度 + S 速度 + 密度 + 未错断的基础底界面（nx*ny，行号） */
    struct Layer3D
    {
	QString		name_;
	float		vel_		= 2000.f;
	float		vs_		= 1150.f;
	float		rho_		= 2000.f;
	QColor		color_;
	/*! 大小 = nx*ny，index = y*nx + x；最后一层不使用。 */
	QVector<float>	bottom_;

	Layer3D() = default;
	Layer3D( const QString& nm, float v, const QColor& c,
		 float r=-1.f, float s=-1.f )
	    : name_(nm), vel_(v), color_(c)
	{
	    rho_ = r<0.f ? (1000.f+0.32f*v) : r;
	    vs_ = s<0.f ? v/1.73f : s;
	}
    };

    /*! 三维平面断层：
	顶面 (row=0) 在 y 中部过 (col_, ny/2)；
	strike_ 为走向角（度，自 +Y 轴转向 +X）；
	dip_   为倾角（度，正值向 +X 倾斜）；
	断层面 u = (x-col)*cos(strike) - (y-ny/2)*sin(strike)
		   - tan(dip)*row >= 0 的一侧为下降盘，整体平移 throw_ 行。 */
    struct Fault3D
    {
	QString		name_		= QStringLiteral("断层");
	int		col_		= 26;
	float		throw_		= 4.f;
	float		dip_		= 0.f;
	float		strike_		= 0.f;
	bool		enabled_	= true;

	Fault3D() = default;
	Fault3D( const QString& nm, int c, float t, float d=0.f, float s=0.f )
	    : name_(nm), col_(c), throw_(t), dip_(d), strike_(s) {}
    };

    /*! 三维震源：col_=x 列、inl_=y 行、row_=z 行，均为 0 基网格索引 */
    struct Source3D
    {
	int		col_		= 30;
	int		inl_		= 30;
	int		row_		= 2;
	bool		enabled_	= true;

	Source3D() = default;
	Source3D( int c, int i, int r ) : col_(c), inl_(i), row_(r) {}
    };

    class Model3D
    {
    public:
	int			nx_		= 61;
	int			ny_		= 61;
	int			nz_		= 51;
	double			dx_		= 10.0;
	double			dz_		= 10.0;

	QVector<Layer3D>	layers_;
	QVector<Fault3D>	faults_;
	QVector<Source3D>	sources_;

	void			reset( int nx, int ny, int nz, float v=2000.f );
	void			flatten( int layeridx, float row );

	/*! 深度 row 处、y 列 ycol 上的断层面 x 列（倾斜/走向平面） */
	float			faultPlaneCol( int idx, float ycol, float row ) const;
	/*! 深度 row 处、x 列 xcol 上的断层面 y 行；近于无交点返回 -1e9 */
	float			faultPlaneY( int idx, float xcol, float row ) const;
	/*! 某 (x,y) 柱在深度 row 的累计断距偏移（行） */
	float			offsetAt( int col, int inl, float row ) const;
	/*! 某柱未错断的基础界面（单调、长度 = 层数） */
	QVector<float>		columnBoundaries( int col, int inl ) const;
	/*! 显示用：第 k 层界面在某柱的错断后行号 */
	float			boundaryRow( int layerIdx, int col, int inl ) const;

	/*! 栅格化为 x 最快的 vp/vs/rho，长度 nx*ny*nz */
	std::vector<float>	grid() const;
	std::vector<float>	shear() const;
	std::vector<float>	density() const;
	/*! 切片层号：XZ(固定 y) 返回 [nz*nx]，YZ(固定 x) 返回 [nz*ny] */
	std::vector<int>	sliceXZ( int yidx ) const;
	std::vector<int>	sliceYZ( int xidx ) const;

	/*! 写 vp/vs/rho 三个 f32 文件（长度 nx*ny*nz） */
	bool			writeF32( const QString& vpf, const QString& vsf,
					  const QString& rhof,
					  QString* err=nullptr ) const;
	/*! 写 Fomo.jl 3D 震源定义（sx/sy/sz，Julia 1 基索引） */
	bool			writeFomoSources( const QString& fn,
						  QString* err=nullptr ) const;

	void			recalcDensityGardner();
	void			recalcShear( float ratio=1.73f );

	int			addFaultAt( int col, float thr, float dip=0.f,
					    float strike=0.f );
	void			removeFault( int idx );
	void			setFault( int idx, int col, float thr,
					  float dip, float strike );

	int			addSource( int col, int inl, int row );
	void			removeSource( int idx );
	void			setSource( int idx, int col, int inl, int row );
	/*! 等间距排列：axis=0 沿 X 线（fixedCol 不用，fixedInl=固定 y），
	    axis=1 沿 Y 线（fixedCol=固定 x，fixedInl 不用） */
	void			setSourcesLine( int axis, int count, int a, int b,
						int fixedCol, int fixedInl, int row );
	QVector<int>		sourceCols() const;
	QVector<int>		sourceInlines() const;
	QVector<int>		sourceRows() const;

	void			pushUndo();
	bool			undo();
	bool			redo();
	bool			canUndo() const { return !undostack_.isEmpty(); }
	bool			canRedo() const { return !redostack_.isEmpty(); }

	/*! 默认示例：6 层 + 1 条斜断层(斜交走向) + 3 个震源 */
	void			makeExample();

    private:
	struct Snapshot
	{
	    QVector<Layer3D>	layers_;
	    QVector<Fault3D>	faults_;
	    QVector<Source3D>	sources_;
	};

	std::vector<int>	layerMap() const;

	QVector<Snapshot>	undostack_;
	QVector<Snapshot>	redostack_;
    };
}

#endif
