/*+
________________________________________________________________________

 层状速度模型数据结构 —— 实现。纯数据 + 栅格化，不依赖任何 UI，
 可独立做数值测试。字节序为小端 float32（与 Fomo / f32 约定一致）。
________________________________________________________________________
-*/

#include "geodevkitlelmodel.h"

#include <QFile>
#include <QFileInfo>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <numeric>


namespace GeoDevLel
{

QColor speedColor( float vel )
{
    // 分段插值：和参考软件色标一致（2000 黄 → 2500 绿 → 3000 蓝 → 3500 紫）
    struct Stop { float v; int r,g,b; };
    static const Stop stops[] = {
	{  500.f, 255,255,220 },
	{ 2000.f, 255,255,  0 },  // 黄
	{ 2500.f, 120,235, 60 },  // 绿
	{ 3000.f,  60,140,235 },  // 蓝
	{ 3500.f, 118, 58,170 },  // 紫
	{ 5000.f, 200, 80,140 },
	{ 9000.f, 255,255,255 }
    };
    const int n = (int)(sizeof(stops)/sizeof(stops[0]));
    if ( vel <= stops[0].v )
	return QColor( stops[0].r, stops[0].g, stops[0].b );
    for ( int i=0; i<n-1; i++ )
    {
	if ( vel <= stops[i+1].v )
	{
	    const float f = (vel-stops[i].v)/(stops[i+1].v-stops[i].v);
	    return QColor( (int)(stops[i].r+f*(stops[i+1].r-stops[i].r)),
			   (int)(stops[i].g+f*(stops[i+1].g-stops[i].g)),
			   (int)(stops[i].b+f*(stops[i+1].b-stops[i].b)) );
	}
    }
    return QColor( stops[n-1].r, stops[n-1].g, stops[n-1].b );
}


void Model::reset( int nx, int nz, float v )
{
    nx_ = nx; nz_ = nz;
    layers_.clear();
    faults_.clear();
    sources_.clear();
    layers_ += Layer( QStringLiteral("层 1"), v, speedColor(v) );
    sources_ += Source( std::max(0,nx/2), 2 );
}


void Model::flatten( int layeridx, float row )
{
    if ( layeridx<0 || layeridx>=layers_.size()-1 ) return;
    layers_[layeridx].bottom_.fill( row, nx_ );
}


float Model::faultPlaneCol( int idx, float row ) const
{
    if ( idx<0 || idx>=faults_.size() ) return (float)nx_;
    const Fault& f = faults_[idx];
    if ( !f.enabled_ ) return (float)nx_;
    const double rad = f.dip_ * 3.14159265358979323846 / 180.0;
    const double shift = std::tan(rad) * (double)std::max(0.f,row);
    return std::clamp((double)f.col_ + shift, 0.0, (double)nx_);
}


float Model::offsetAt( int col, float row ) const
{
    float off = 0.f;
    for ( int fi=0; fi<faults_.size(); fi++ )
    {
	const Fault& f = faults_[fi];
	if ( !f.enabled_ ) continue;
	if ( (float)col >= faultPlaneCol(fi,row) ) off += f.throw_;
    }
    return off;
}


QVector<float> Model::columnOffsets() const
{
    QVector<float> off( nx_, 0.f );
    const float midrow = (float)nz_ * 0.5f;
    for ( int i=0; i<nx_; i++ )
	off[i] = offsetAt( i, midrow );
    return off;
}


QVector<float> Model::columnBoundaries( int col ) const
{
    const int nl = layers_.size();
    QVector<float> bd( nl );
    if ( nl<=0 ) return bd;
    for ( int k=0; k<nl-1; k++ )
    {
	const QVector<float>& b = layers_[k].bottom_;
	float d = (float)nz_;
	if ( b.size()>col )
	{
	    d = b.at(col);
	    if ( d<0.f ) d=0.f;
	    if ( d>(float)nz_ ) d=(float)nz_;
	}
	if ( k>0 && d<bd[k-1] ) d = bd[k-1];  // 单调不递减
	bd[k] = d;
    }
    bd[nl-1] = (float)nz_;
    return bd;
}


float Model::boundaryRow( int k, int i ) const
{
    if ( k<0 || i<0 || i>=nx_ ) return (float)nz_;
    const QVector<float> bd = columnBoundaries( i );
    if ( k>=bd.size() ) return (float)nz_;
    float row = bd[k];
    for ( int it=0; it<3; it++ )
    {
	const float next = bd[k] + offsetAt( i, row );
	if ( qAbs(next-row)<0.01f ) { row=next; break; }
	row = next;
    }
    return std::clamp( row, 0.f, (float)nz_ );
}


std::vector<int> Model::layerMap() const
{
    std::vector<int> lm( (size_t)nx_*nz_, 0 );
    if ( layers_.isEmpty() || nx_<=0 || nz_<=0 ) return lm;
    const int nl = layers_.size();

    for ( int j=0; j<nz_; j++ )
    {
	const float depth = (float)j + 0.5f;
	for ( int i=0; i<nx_; i++ )
	{
	    QVector<float> bd = columnBoundaries( i );
	    const float o = offsetAt( i, depth );
	    for ( int k=0; k<nl-1; k++ )
	    {
		bd[k] += o;
		if ( k>0 && bd[k]<bd[k-1] ) bd[k] = bd[k-1];
		if ( bd[k]<0.f ) bd[k]=0.f;
		if ( bd[k]>(float)nz_ ) bd[k]=(float)nz_;
	    }
	    bd[nl-1] = (float)nz_;
	    int k = 0;
	    while ( k<nl-1 && depth>=bd[k] ) k++;
	    lm[(size_t)j*nx_+i] = k;
	}
    }
    return lm;
}


std::vector<float> Model::grid() const
{
    const std::vector<int> lm = layerMap();
    std::vector<float> vp( lm.size(), 0.f );
    for ( size_t i=0; i<lm.size(); i++ )
	vp[i] = lm[i]<layers_.size() ? layers_[lm[i]].vel_ : 0.f;
    return vp;
}


std::vector<float> Model::shear() const
{
    const std::vector<int> lm = layerMap();
    std::vector<float> vs( lm.size(), 1000.f );
    for ( size_t i=0; i<lm.size(); i++ )
	vs[i] = lm[i]<layers_.size() ?
		std::max( 1.f, layers_[lm[i]].vs_ ) : 1000.f;
    return vs;
}


std::vector<float> Model::density() const
{
    const std::vector<int> lm = layerMap();
    std::vector<float> rho( lm.size(), 2000.f );
    for ( size_t i=0; i<lm.size(); i++ )
	rho[i] = lm[i]<layers_.size() ? layers_[lm[i]].rho_ : 2000.f;
    return rho;
}


void Model::recalcDensityGardner()
{
    for ( Layer& lyr : layers_ )
	lyr.rho_ = 1000.f + 0.32f*lyr.vel_;
}


void Model::recalcShear( float ratio )
{
    if ( ratio<1.01f ) ratio = 1.73f;
    for ( Layer& lyr : layers_ )
	lyr.vs_ = lyr.vel_/ratio;
}


int Model::addFaultAt( int col, float thr, float dip )
{
    Fault f( QStringLiteral("断层 %1").arg(faults_.size()+1), col, thr, dip );
    faults_ += f;
    return faults_.size()-1;
}


void Model::removeFault( int idx )
{
    if ( idx>=0 && idx<faults_.size() ) faults_.remove( idx );
}


void Model::setFault( int idx, int col, float thr, float dip )
{
    if ( idx<0 || idx>=faults_.size() ) return;
    faults_[idx].col_ = col;
    faults_[idx].throw_ = thr;
    faults_[idx].dip_ = dip;
}


bool Model::writeF32( const QString& vpf, const QString& rhof, QString* err ) const
{
    const std::vector<float> vp = grid();
    const std::vector<float> rho = density();
    const qint64 nbytes = (qint64)(vp.size()*sizeof(float));
    if ( nbytes<=0 )
    {
	if ( err ) *err = QStringLiteral("速度模型为空。");
	return false;
    }

    QFile fv( vpf );
    if ( !fv.open(QIODevice::WriteOnly) )
    {
	if ( err ) *err = fv.errorString();
	return false;
    }
    if ( fv.write((const char*)vp.data(), nbytes)!=nbytes )
    {
	if ( err ) *err = fv.errorString();
	return false;
    }
    fv.close();

    QFile fr( rhof );
    if ( !fr.open(QIODevice::WriteOnly) )
    {
	if ( err ) *err = fr.errorString();
	return false;
    }
    if ( fr.write((const char*)rho.data(), nbytes)!=nbytes )
    {
	if ( err ) *err = fr.errorString();
	return false;
    }
    fr.close();
    return true;
}


bool Model::writeFomoSources( const QString& fn, QString* err ) const
{
    QStringList cols, rows;
    for ( const Source& s : sources_ )
    {
	if ( !s.enabled_ ) continue;
	cols << QString::number( std::clamp(s.col_+1,1,nx_) );
	rows << QString::number( std::clamp(s.row_+1,1,nz_) );
    }
    if ( cols.isEmpty() )
    {
	if ( err ) *err = QStringLiteral("没有启用的震源。");
	return false;
    }

    const QString txt = QStringLiteral(
	"# Fomo.jl 2D source geometry\n"
	"# 0-based editor indices were converted to Julia 1-based grid indices\n"
	"nx=%1\nnz=%2\nnsrc=%3\n"
	"sx=[%4]\nsz=[%5]\n" )
	.arg(nx_).arg(nz_).arg(cols.size())
	.arg(cols.join(QStringLiteral(",")))
	.arg(rows.join(QStringLiteral(",")));

    QFile f( fn );
    const QByteArray bytes = txt.toLocal8Bit();
    if ( !f.open(QIODevice::WriteOnly) || f.write(bytes)!=bytes.size() )
    {
	if ( err ) *err = f.errorString();
	return false;
    }
    return true;
}


int Model::addSource( int col, int row )
{
    sources_ += Source( std::clamp(col,0,nx_-1), std::clamp(row,0,nz_-1) );
    return sources_.size()-1;
}


void Model::removeSource( int idx )
{
    if ( idx>=0 && idx<sources_.size() ) sources_.remove( idx );
}


void Model::setSource( int idx, int col, int row )
{
    if ( idx<0 || idx>=sources_.size() ) return;
    sources_[idx].col_ = std::clamp( col, 0, nx_-1 );
    sources_[idx].row_ = std::clamp( row, 0, nz_-1 );
}


void Model::setSourcesUniform( int count, int col0, int col1, int row )
{
    sources_.clear();
    const int n = std::max( 1, count );
    const int a = std::clamp( std::min(col0,col1), 0, nx_-1 );
    const int b = std::clamp( std::max(col0,col1), 0, nx_-1 );
    for ( int i=0; i<n; i++ )
    {
	const int c = n==1 ? a : qRound( a + (double)(b-a)*i/(n-1) );
	sources_ += Source( c, std::clamp(row,0,nz_-1) );
    }
}


QVector<int> Model::sourceCols() const
{
    QVector<int> ret;
    for ( const Source& s : sources_ )
	if ( s.enabled_ ) ret += std::clamp(s.col_+1,1,nx_);
    return ret;
}


QVector<int> Model::sourceRows() const
{
    QVector<int> ret;
    for ( const Source& s : sources_ )
	if ( s.enabled_ ) ret += std::clamp(s.row_+1,1,nz_);
    return ret;
}


bool Model::fromGrid( const std::vector<float>& vp, int nx, int nz,
		      int nlayers, QString* err )
{
    if ( nx<=0 || nz<=0 || nlayers<1 ||
	 vp.size()!=(size_t)nx*nz )
    {
	if ( err ) *err = QStringLiteral("网格尺寸或层数无效。");
	return false;
    }

    // 1) 统计速度直方图（量化到 25 m/s），取出现最多的 nlayers 个速度作为层速度
    std::map<int,size_t> hist;
    for ( float v : vp )
    {
	const int q = std::max(0,(int)std::lround(v/25.f))*25;
	hist[q]++;
    }
    std::vector<std::pair<size_t,int> > ranked;
    for ( const auto& kv : hist ) ranked.push_back( std::make_pair(kv.second,kv.first) );
    std::sort( ranked.begin(), ranked.end(),
	       [](const std::pair<size_t,int>& a,const std::pair<size_t,int>& b){
		   return a.first>b.first; } );
    std::vector<int> speeds;
    for ( const auto& p : ranked )
    {
	if ( (int)speeds.size()>=nlayers ) break;
	speeds.push_back( p.second );
    }
    std::sort( speeds.begin(), speeds.end() );
    while ( (int)speeds.size()<nlayers )
	speeds.push_back( speeds.empty()?2000:speeds.back() );

    // 2) 逐列把每个采样归到最近层，检测界面（保留阶梯）
    nx_ = nx; nz_ = nz;
    layers_.clear();
    faults_.clear();
    for ( int k=0; k<nlayers; k++ )
    {
	const float v = (float)speeds[k];
	layers_ += Layer( QStringLiteral("层 %1").arg(k+1), v, speedColor(v) );
    }
    QVector<QVector<float> > bottoms( nlayers-1 );
    for ( int k=0; k<nlayers-1; k++ )
	bottoms[k].fill( (float)nz_, nx_ );

    for ( int i=0; i<nx_; i++ )
    {
	std::vector<int> colcls( nz_ );
	for ( int j=0; j<nz_; j++ )
	{
	    const float v = vp[(size_t)j*nx_+i];
	    int best=0; int bd=100000000;
	    for ( int k=0; k<(int)speeds.size(); k++ )
	    {
		const int d = std::abs( (int)std::lround(v)-speeds[k] );
		if ( d<bd ) { bd=d; best=k; }
	    }
	    colcls[j] = best;
	}
	for ( int k=0; k<nlayers-1; k++ )
	{
	    for ( int j=0; j<nz_; j++ )
	    {
		if ( colcls[j]>k )
		{
		    bottoms[k][i] = (float)j;
		    break;
		}
	    }
	}
    }
    for ( int k=0; k<nlayers-1; k++ )
    {
	layers_[k].bottom_ = bottoms[k];
	for ( int i=1; i<nx_; i++ )
	    if ( layers_[k].bottom_[i]<layers_[k].bottom_[i-1] )
		layers_[k].bottom_[i] = layers_[k].bottom_[i-1];
    }
    return true;
}


void Model::pushUndo()
{
    Snapshot s;
    s.layers_ = layers_;
    s.faults_ = faults_;
    s.sources_ = sources_;
    undostack_ += s;
    if ( undostack_.size()>80 ) undostack_.remove(0);
    redostack_.clear();
}


bool Model::undo()
{
    if ( undostack_.isEmpty() ) return false;
    Snapshot cur;
    cur.layers_ = layers_;
    cur.faults_ = faults_;
    cur.sources_ = sources_;
    redostack_ += cur;
    const Snapshot s = undostack_.takeLast();
    layers_ = s.layers_;
    faults_ = s.faults_;
    sources_ = s.sources_;
    return true;
}


bool Model::redo()
{
    if ( redostack_.isEmpty() ) return false;
    Snapshot cur;
    cur.layers_ = layers_;
    cur.faults_ = faults_;
    cur.sources_ = sources_;
    undostack_ += cur;
    const Snapshot s = redostack_.takeLast();
    layers_ = s.layers_;
    faults_ = s.faults_;
    sources_ = s.sources_;
    return true;
}


void Model::makeExample()
{
    reset( 120, 100, 1800.f );
    // 近似参考图的 9 层：浅黄→绿→蓝→紫→绿→紫→青→紫褐
    const float vps[] = { 1800.f, 2350.f, 2700.f, 2950.f, 2550.f,
			  3100.f, 2820.f, 3300.f, 3450.f };
    const float vss[] = { 1050.f, 1380.f, 1580.f, 1720.f, 1490.f,
			  1810.f, 1650.f, 1930.f, 2010.f };
    const float depths[] = { 15.f, 30.f, 43.f, 51.f, 56.f, 63.f, 70.f, 78.f };
    const int nl = (int)(sizeof(vps)/sizeof(vps[0]));
    const int nb = (int)(sizeof(depths)/sizeof(depths[0]));

    layers_.clear();
    for ( int k=0; k<nl; k++ )
    {
	Layer lyr( QStringLiteral("层 %1").arg(k+1),
		   vps[k], speedColor(vps[k]), -1.f, vss[k] );
	layers_ += lyr;
	if ( k<nb )
	{
	    layers_[k].bottom_.resize( nx_ );
	    for ( int i=0; i<nx_; i++ )
	    {
		// 轻微自然起伏（每列 0~1 行的平滑扰动）
		const float wob = 0.5f*std::sin((float)i/9.f+k) + 0.4f*std::cos((float)i/17.f);
		layers_[k].bottom_[i] = depths[k] + wob;
	    }
	}
    }
    // 两条倾斜断层：顶部位置、断距、倾角（0=直立，正=向右倾）
    faults_.clear();
    addFaultAt( 42, 7.f, 6.f );   // F1：向下右倾，右盘下降 7 行
    addFaultAt( 86, -5.f, -4.f ); // F2：向下左倾，右盘上升 5 行

    // 默认 5 个震源等间距排列，位于近地表第 2 行（0 基）
    setSourcesUniform( 5, 10, nx_-10, 2 );
}

} // namespace GeoDevLel
