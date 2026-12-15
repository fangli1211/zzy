/*+
________________________________________________________________________

 三维层状速度模型数据结构 —— 实现。纯数据 + 栅格化，不依赖任何 UI，
 可独立做数值测试。字节序为小端 float32（与 Fomo / f32 约定一致）。
________________________________________________________________________
-*/

#include "geodevkitlelmodel3d.h"

#include <QFile>
#include <QStringList>

#include <algorithm>
#include <cmath>

using GeoDevLel::speedColor;


namespace GeoDevLel3D
{

static const double kPi = 3.14159265358979323846;


void Model3D::reset( int nx, int ny, int nz, float v )
{
    nx_ = std::max( 4, nx );
    ny_ = std::max( 4, ny );
    nz_ = std::max( 4, nz );
    layers_.clear();
    faults_.clear();
    sources_.clear();
    layers_ += Layer3D( QStringLiteral("层 1"), v, speedColor(v) );
    sources_ += Source3D( nx_/2, ny_/2, 2 );
}


void Model3D::flatten( int layeridx, float row )
{
    if ( layeridx<0 || layeridx>=layers_.size()-1 ) return;
    layers_[layeridx].bottom_.fill( row, nx_*ny_ );
}


float Model3D::faultPlaneCol( int idx, float ycol, float row ) const
{
    if ( idx<0 || idx>=faults_.size() ) return (float)nx_;
    const Fault3D& f = faults_[idx];
    if ( !f.enabled_ ) return (float)nx_;
    const double a = f.strike_ * kPi / 180.0;
    const double d = f.dip_ * kPi / 180.0;
    const double ca = std::cos( a );
    if ( std::abs(ca)<0.02 )
	return (float)f.col_;
    const double yc = (double)ycol - (double)(ny_-1)*0.5;
    const double shift = std::tan( d ) * std::max( 0.f, row );
    const double x = (double)f.col_ + (yc*std::sin(a) + shift) / ca;
    return (float)std::clamp( x, -1e6, 1e6 );
}


float Model3D::faultPlaneY( int idx, float xcol, float row ) const
{
    if ( idx<0 || idx>=faults_.size() ) return -1e9f;
    const Fault3D& f = faults_[idx];
    if ( !f.enabled_ ) return -1e9f;
    const double a = f.strike_ * kPi / 180.0;
    const double sa = std::sin( a );
    if ( std::abs(sa)<0.02 ) return -1e9f;
    const double d = f.dip_ * kPi / 180.0;
    const double shift = std::tan( d ) * std::max( 0.f, row );
    const double yc = (((double)xcol - (double)f.col_)*std::cos(a) - shift) / sa;
    return (float)((double)(ny_-1)*0.5 + yc);
}


float Model3D::offsetAt( int col, int inl, float row ) const
{
    float off = 0.f;
    for ( int fi=0; fi<faults_.size(); fi++ )
    {
	const Fault3D& f = faults_[fi];
	if ( !f.enabled_ ) continue;
	if ( (float)col >= faultPlaneCol( fi, (float)inl, row ) )
	    off += f.throw_;
    }
    return off;
}


QVector<float> Model3D::columnBoundaries( int col, int inl ) const
{
    const int nl = layers_.size();
    QVector<float> bd( nl );
    if ( nl<=0 ) return bd;
    const int cidx = inl*nx_ + col;
    for ( int k=0; k<nl-1; k++ )
    {
	const QVector<float>& b = layers_[k].bottom_;
	float d = (float)nz_;
	if ( b.size()==nx_*ny_ )
	{
	    d = b.at( cidx );
	    if ( d<0.f ) d=0.f;
	    if ( d>(float)nz_ ) d=(float)nz_;
	}
	if ( k>0 && d<bd[k-1] ) d = bd[k-1];
	bd[k] = d;
    }
    bd[nl-1] = (float)nz_;
    return bd;
}


float Model3D::boundaryRow( int k, int i, int j ) const
{
    if ( k<0 || i<0 || i>=nx_ || j<0 || j>=ny_ ) return (float)nz_;
    const QVector<float> bd = columnBoundaries( i, j );
    if ( k>=bd.size() ) return (float)nz_;
    float row = bd[k];
    for ( int it=0; it<3; it++ )
    {
	const float next = bd[k] + offsetAt( i, j, row );
	if ( std::abs(next-row)<0.01f ) { row=next; break; }
	row = next;
    }
    return std::clamp( row, 0.f, (float)nz_ );
}


static int layerAtDepth( const QVector<float>& base, float offset,
			 int nz, int nl, float depth )
{
    if ( nl<=1 ) return 0;
    QVector<float> bd = base;
    for ( int k=0; k<nl-1; k++ )
    {
	bd[k] += offset;
	if ( k>0 && bd[k]<bd[k-1] ) bd[k] = bd[k-1];
	if ( bd[k]<0.f ) bd[k]=0.f;
	if ( bd[k]>(float)nz ) bd[k]=(float)nz;
    }
    bd[nl-1] = (float)nz;
    int k = 0;
    while ( k<nl-1 && depth>=bd[k] ) k++;
    return k;
}


std::vector<int> Model3D::layerMap() const
{
    std::vector<int> lm( (size_t)nx_*ny_*nz_, 0 );
    if ( layers_.isEmpty() || nx_<=0 || ny_<=0 || nz_<=0 ) return lm;
    const int nl = layers_.size();
    for ( int j=0; j<ny_; j++ )
    {
	for ( int i=0; i<nx_; i++ )
	{
	    const QVector<float> bd = columnBoundaries( i, j );
	    for ( int k=0; k<nz_; k++ )
	    {
		const float depth = (float)k + 0.5f;
		const float o = offsetAt( i, j, depth );
		lm[((size_t)k*ny_+j)*nx_+i] = layerAtDepth( bd, o, nz_, nl, depth );
	    }
	}
    }
    return lm;
}


std::vector<float> Model3D::grid() const
{
    const std::vector<int> lm = layerMap();
    std::vector<float> vp( lm.size(), 0.f );
    for ( size_t i=0; i<lm.size(); i++ )
	vp[i] = lm[i]<layers_.size() ? layers_[lm[i]].vel_ : 0.f;
    return vp;
}


std::vector<float> Model3D::shear() const
{
    const std::vector<int> lm = layerMap();
    std::vector<float> vs( lm.size(), 1000.f );
    for ( size_t i=0; i<lm.size(); i++ )
	vs[i] = lm[i]<layers_.size() ?
		std::max( 1.f, layers_[lm[i]].vs_ ) : 1000.f;
    return vs;
}


std::vector<float> Model3D::density() const
{
    const std::vector<int> lm = layerMap();
    std::vector<float> rho( lm.size(), 2000.f );
    for ( size_t i=0; i<lm.size(); i++ )
	rho[i] = lm[i]<layers_.size() ? layers_[lm[i]].rho_ : 2000.f;
    return rho;
}


std::vector<int> Model3D::sliceXZ( int yidx ) const
{
    yidx = std::clamp( yidx, 0, ny_-1 );
    std::vector<int> lm( (size_t)nz_*nx_, 0 );
    if ( layers_.isEmpty() || nx_<=0 || nz_<=0 ) return lm;
    const int nl = layers_.size();
    for ( int i=0; i<nx_; i++ )
    {
	const QVector<float> bd = columnBoundaries( i, yidx );
	for ( int j=0; j<nz_; j++ )
	{
	    const float depth = (float)j + 0.5f;
	    const float o = offsetAt( i, yidx, depth );
	    lm[(size_t)j*nx_+i] = layerAtDepth( bd, o, nz_, nl, depth );
	}
    }
    return lm;
}


std::vector<int> Model3D::sliceYZ( int xidx ) const
{
    xidx = std::clamp( xidx, 0, nx_-1 );
    std::vector<int> lm( (size_t)nz_*ny_, 0 );
    if ( layers_.isEmpty() || ny_<=0 || nz_<=0 ) return lm;
    const int nl = layers_.size();
    for ( int j=0; j<ny_; j++ )
    {
	const QVector<float> bd = columnBoundaries( xidx, j );
	for ( int k=0; k<nz_; k++ )
	{
	    const float depth = (float)k + 0.5f;
	    const float o = offsetAt( xidx, j, depth );
	    lm[(size_t)k*ny_+j] = layerAtDepth( bd, o, nz_, nl, depth );
	}
    }
    return lm;
}


static bool writeOneF32( const QString& fn, const std::vector<float>& d,
			 QString* err )
{
    QFile f( fn );
    if ( !f.open(QIODevice::WriteOnly) )
    {
	if ( err ) *err = f.errorString();
	return false;
    }
    const qint64 nbytes = (qint64)( d.size()*sizeof(float) );
    if ( f.write( (const char*)d.data(), nbytes )!=nbytes )
    {
	if ( err ) *err = f.errorString();
	return false;
    }
    f.close();
    return true;
}


bool Model3D::writeF32( const QString& vpf, const QString& vsf,
			const QString& rhof, QString* err ) const
{
    if ( (qint64)nx_*ny_*nz_<=0 )
    {
	if ( err ) *err = QStringLiteral("三维速度模型为空。");
	return false;
    }
    return writeOneF32( vpf, grid(), err ) &&
	   writeOneF32( vsf, shear(), err ) &&
	   writeOneF32( rhof, density(), err );
}


bool Model3D::writeFomoSources( const QString& fn, QString* err ) const
{
    QStringList sx, sy, sz;
    for ( const Source3D& s : sources_ )
    {
	if ( !s.enabled_ ) continue;
	sx << QString::number( std::clamp(s.col_+1,1,nx_) );
	sy << QString::number( std::clamp(s.inl_+1,1,ny_) );
	sz << QString::number( std::clamp(s.row_+1,1,nz_) );
    }
    if ( sx.isEmpty() )
    {
	if ( err ) *err = QStringLiteral("没有启用的震源。");
	return false;
    }
    const QString txt = QStringLiteral(
	"# Fomo.jl 3D source geometry\n"
	"# 0-based editor indices converted to Julia 1-based grid indices\n"
	"nx=%1\nny=%2\nnz=%3\nnsrc=%4\n"
	"sx=[%5]\nsy=[%6]\nsz=[%7]\n" )
	.arg(nx_).arg(ny_).arg(nz_).arg(sx.size())
	.arg(sx.join(QStringLiteral(",")))
	.arg(sy.join(QStringLiteral(",")))
	.arg(sz.join(QStringLiteral(",")));
    QFile f( fn );
    const QByteArray bytes = txt.toLocal8Bit();
    if ( !f.open(QIODevice::WriteOnly) || f.write(bytes)!=bytes.size() )
    {
	if ( err ) *err = f.errorString();
	return false;
    }
    return true;
}


void Model3D::recalcDensityGardner()
{
    for ( Layer3D& lyr : layers_ )
	lyr.rho_ = 1000.f + 0.32f*lyr.vel_;
}


void Model3D::recalcShear( float ratio )
{
    if ( ratio<1.01f ) ratio = 1.73f;
    for ( Layer3D& lyr : layers_ )
	lyr.vs_ = lyr.vel_/ratio;
}


int Model3D::addFaultAt( int col, float thr, float dip, float strike )
{
    Fault3D f( QStringLiteral("断层 %1").arg(faults_.size()+1),
	       std::clamp(col,1,std::max(1,nx_-1)), thr, dip, strike );
    faults_ += f;
    return faults_.size()-1;
}


void Model3D::removeFault( int idx )
{
    if ( idx>=0 && idx<faults_.size() ) faults_.remove( idx );
}


void Model3D::setFault( int idx, int col, float thr, float dip, float strike )
{
    if ( idx<0 || idx>=faults_.size() ) return;
    faults_[idx].col_ = std::clamp( col, 1, std::max(1,nx_-1) );
    faults_[idx].throw_ = thr;
    faults_[idx].dip_ = std::clamp( dip, -85.f, 85.f );
    faults_[idx].strike_ = std::clamp( strike, -60.f, 60.f );
}


int Model3D::addSource( int col, int inl, int row )
{
    sources_ += Source3D( std::clamp(col,0,nx_-1),
			  std::clamp(inl,0,ny_-1),
			  std::clamp(row,0,nz_-1) );
    return sources_.size()-1;
}


void Model3D::removeSource( int idx )
{
    if ( idx>=0 && idx<sources_.size() ) sources_.remove( idx );
}


void Model3D::setSource( int idx, int col, int inl, int row )
{
    if ( idx<0 || idx>=sources_.size() ) return;
    sources_[idx].col_ = std::clamp( col, 0, nx_-1 );
    sources_[idx].inl_ = std::clamp( inl, 0, ny_-1 );
    sources_[idx].row_ = std::clamp( row, 0, nz_-1 );
}


void Model3D::setSourcesLine( int axis, int count, int a, int b,
			      int fixedCol, int fixedInl, int row )
{
    sources_.clear();
    const int n = std::max( 1, count );
    const int maxrange = axis==0 ? nx_-1 : ny_-1;
    const int lo = std::clamp( std::min(a,b), 0, maxrange );
    const int hi = std::clamp( std::max(a,b), 0, maxrange );
    const int z = std::clamp( row, 0, nz_-1 );
    for ( int i=0; i<n; i++ )
    {
	const int v = n==1 ? lo : qRound( lo + (double)(hi-lo)*i/(n-1) );
	if ( axis==0 )
	    sources_ += Source3D( v, std::clamp(fixedInl,0,ny_-1), z );
	else
	    sources_ += Source3D( std::clamp(fixedCol,0,nx_-1), v, z );
    }
}


QVector<int> Model3D::sourceCols() const
{
    QVector<int> ret;
    for ( const Source3D& s : sources_ )
	if ( s.enabled_ ) ret += std::clamp( s.col_+1, 1, nx_ );
    return ret;
}


QVector<int> Model3D::sourceInlines() const
{
    QVector<int> ret;
    for ( const Source3D& s : sources_ )
	if ( s.enabled_ ) ret += std::clamp( s.inl_+1, 1, ny_ );
    return ret;
}


QVector<int> Model3D::sourceRows() const
{
    QVector<int> ret;
    for ( const Source3D& s : sources_ )
	if ( s.enabled_ ) ret += std::clamp( s.row_+1, 1, nz_ );
    return ret;
}


void Model3D::pushUndo()
{
    Snapshot s;
    s.layers_ = layers_;
    s.faults_ = faults_;
    s.sources_ = sources_;
    undostack_ += s;
    if ( undostack_.size()>60 ) undostack_.remove(0);
    redostack_.clear();
}


bool Model3D::undo()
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


bool Model3D::redo()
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


void Model3D::makeExample()
{
    reset( 61, 61, 51, 2000.f );
    const float vps[] = { 2000.f, 2400.f, 2800.f, 3100.f, 2700.f, 3200.f };
    const float vss[] = { 1150.f, 1390.f, 1620.f, 1790.f, 1560.f, 1850.f };
    const float depths[] = { 10.f, 20.f, 28.f, 34.f, 41.f };
    const int nl = (int)(sizeof(vps)/sizeof(vps[0]));
    const int nb = (int)(sizeof(depths)/sizeof(depths[0]));

    layers_.clear();
    for ( int k=0; k<nl; k++ )
    {
	Layer3D lyr( QStringLiteral("层 %1").arg(k+1),
		     vps[k], speedColor(vps[k]), -1.f, vss[k] );
	layers_ += lyr;
	if ( k<nb )
	{
	    QVector<float>& b = layers_[k].bottom_;
	    b.resize( nx_*ny_ );
	    for ( int j=0; j<ny_; j++ )
		for ( int i=0; i<nx_; i++ )
		{
		    const float wob = 0.6f*std::sin((float)i/7.f+k)
				    + 0.5f*std::cos((float)j/8.f+0.6f*k);
		    b[j*nx_+i] = std::clamp( depths[k]+wob, 1.f, (float)nz_-2.f );
		}
	}
    }
    faults_.clear();
    addFaultAt( 26, 4.f, 10.f, 15.f );   // 顶列 26、断距 +4 行、倾角 10°、走向 15°
    sources_.clear();
    setSourcesLine( 0, 3, 16, 44, 0, ny_/2, 15 ); // 沿 X 线 3 个源（深度 15 行，避开吸收边界）
}

} // namespace GeoDevLel3D
