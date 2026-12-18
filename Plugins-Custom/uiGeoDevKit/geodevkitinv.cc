/*+
________________________________________________________________________

 地震反演引擎（叠后） —— 实现

 流程严格对应《OpendTect 软件反演部分》：
   ① 井震标定与子波提取（Tie Well to Seismic）
      - 通过 Well::MGR() 读取井轨迹、时深模型 (D2T) 与测井曲线
        (P-Impedance / Density / Vp / Vs / Sonic)；
      - 把测井曲线按 D2T 映射到地震 TWT 网格，算反射系数序列；
      - 在 ±maxlag 内搜索时移，用正则化最小二乘从井旁地震道提取
        复合子波，输出合成记录、相关系数与主频。
   ② 低频模型（Low-Frequency Model）
      - 井剖面 ln(AI) 与 Vp/Vs 平滑后按井距反距离加权（IDW）
        插值到三维网格。
   ③ 反演计算
      - 逐道稀疏脉冲反演（FISTA + L1 软阈值）或频域 Wiener 正则化；
      - 积分反射系数并叠加低频模型得到 P 波阻抗；
      - Vp/Vs 由井控低频比值模型给出；
      - 井点处与测井 AI 对比给出相关系数 / 相对 RMSE。
   ④ 成果写回当前工区 CBVS 时间域体（SeisTrcWriter / IOM）。
________________________________________________________________________
-*/

#include <QFile>
#include <QTextStream>

#include "geodevkitinv.h"

#include "uigeodevkitmod.h"

#include "binid.h"
#include "bufstringset.h"
#include "commondefs.h"
#include "coord.h"
#include "ctxtioobj.h"
#include "iodir.h"
#include "iodirentry.h"
#include "ioman.h"
#include "ioobj.h"
#include "multiid.h"
#include "ptrman.h"
#include "refcount.h"
#include "samplingdata.h"
#include "seiscbvs.h"
#include "seisioobjinfo.h"
#include "seisread.h"
#include "seiswrite.h"
#include "seistrc.h"
#include "survinfo.h"
#include "transl.h"
#include "trckeyzsampling.h"
#include "uiseissel.h"
#include "uistring.h"
#include "zdomain.h"

#include "welld2tmodel.h"
#include "welldata.h"
#include "welllog.h"
#include "welllogset.h"
#include "wellman.h"
#include "welltrack.h"
#include "welltransl.h"
#include "wellwriter.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QRegularExpression>
#include <QStringList>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstring>
#include <functional>
#include <limits>
#include <vector>


namespace
{

const double PI = 3.14159265358979323846;

static double clampD( double v, double lo, double hi )
{ return v<lo ? lo : ( v>hi ? hi : v ); }

static float clampF( float v, float lo, float hi )
{ return v<lo ? lo : ( v>hi ? hi : v ); }


/*---------------- FFT / 卷积算子 ---------------------------------------*/

static void fftRadix2( std::vector<std::complex<float>>& a, bool inverse )
{
    const int n = (int)a.size();
    for ( int i=1, j=0; i<n; i++ )
    {
	int bit = n>>1;
	for ( ; j & bit; bit >>= 1 )
	    j ^= bit;
	j ^= bit;
	if ( i<j )
	    std::swap( a[i], a[j] );
    }
    for ( int len=2; len<=n; len<<=1 )
    {
	const double ang = 2.0*PI/(double)len * (inverse ? 1.0 : -1.0);
	const std::complex<float> wlen( (float)std::cos(ang),
					(float)std::sin(ang) );
	for ( int i=0; i<n; i+=len )
	{
	    std::complex<float> w(1.f,0.f);
	    for ( int j=0; j<len/2; j++ )
	    {
		const std::complex<float> u = a[i+j];
		const std::complex<float> v = a[i+j+len/2]*w;
		a[i+j] = u+v;
		a[i+j+len/2] = u-v;
		w *= wlen;
	    }
	}
    }
    if ( inverse )
    {
	const float inv = 1.f/(float)n;
	for ( auto& v : a )
	    v *= inv;
    }
}

static int nextPow2( int n )
{
    int p = 1;
    while ( p<n ) p <<= 1;
    return p;
}

struct WaveletOp
{
    int			nz = 0;
    int			N = 0;
    std::vector<std::complex<float>> Wf;
    float		norm2 = 0.f;	// max |W(f)|^2

    void init( int nz_, const std::vector<float>& w, int shift=0 )
    {
	nz = nz_;
	const int L = (int)w.size();
	N = nextPow2( nz + std::max(L,1) + 2*std::abs(shift) + 4 );
	Wf.assign( N, std::complex<float>(0.f,0.f) );
	for ( int j=0; j<L && j<N; j++ )
	{
	    int idx = (shift + j) % N;
	    if ( idx<0 ) idx += N;
	    Wf[idx] += std::complex<float>( w[j], 0.f );
	}
	fftRadix2( Wf, false );
	norm2 = 0.f;
	for ( const auto& v : Wf )
	    norm2 = std::max( norm2, std::norm(v) );
    }

    void apply( const float* in, float* out, bool adjoint,
		std::vector<std::complex<float>>& buf ) const
    {
	buf.resize( N );
	for ( int i=0; i<N; i++ )
	    buf[i] = std::complex<float>( i<nz ? in[i] : 0.f, 0.f );
	fftRadix2( buf, false );
	if ( adjoint )
	{
	    for ( int i=0; i<N; i++ )
		buf[i] *= std::conj( Wf[i] );
	}
	else
	{
	    for ( int i=0; i<N; i++ )
		buf[i] *= Wf[i];
	}
	fftRadix2( buf, true );
	for ( int i=0; i<nz; i++ )
	    out[i] = buf[i].real();
    }
};


/*---------------- 井数据读取 ------------------------------------------*/

struct WellAccess
{
    RefMan<Well::Data>		wd;
    const Well::Track*		trck = nullptr;
    const Well::D2TModel*	d2t = nullptr;
    const Well::Log*		ai = nullptr;
    const Well::Log*		rho = nullptr;
    const Well::Log*		vp = nullptr;
    const Well::Log*		vs = nullptr;
    const Well::Log*		sonic = nullptr;
    double			aiScale = 1.0;
    double			rhoScale = 1.0;
    double			vpScale = 1.0;
    double			vsScale = 1.0;
    bool			aiFromVpRho = false;
    Coord			coord;
    int				inl = 0;
    int				crl = 0;
    double			coverT0 = 0.0;	// seconds TWT
    double			coverT1 = 0.0;
    QStringList			logsFound;
    QStringList			allLogNames;
    // Optional time-domain AI table (Jason TimeAlignedWells). When set,
    // sampleAt() reads AI directly by TWT, bypassing the D2T model.
    std::vector<double>		twtai_t;	// ms
    std::vector<float>		twtai_v;	// ai, SI style
    bool			twtai_ok = false;
};

static bool logMean( const Well::Log* log, double& mean )
{
    mean = 0.0;
    if ( !log )
	return false;
    const int n = log->size();
    double sum = 0.0;
    int nvalid = 0;
    for ( int i=0; i<n; i++ )
    {
	const float v = log->value( i );
	if ( mIsUdf(v) )
	    continue;
	sum += v;
	nvalid++;
    }
    if ( nvalid<2 )
	return false;
    mean = sum/(double)nvalid;
    return true;
}

static QStringList tokenize( const QString& s )
{
    QStringList out;
    QString cur;
    for ( QChar c : s )
    {
	if ( c.isLetterOrNumber() )
	    cur += c.toLower();
	else if ( !cur.isEmpty() )
	{
	    out.append( cur );
	    cur.clear();
	}
    }
    if ( !cur.isEmpty() )
	out.append( cur );
    return out;
}

static int scoreLog( const Well::Log& log, int kind )
{
    // kind: 0=AI, 1=rho, 2=vp, 3=vs, 4=sonic
    const QString raw = QString::fromLocal8Bit( log.name().buf() ) +
			QStringLiteral("|") +
			QString::fromLocal8Bit( log.mnemonicLabel() );
    const QString lc = raw.toLower();
    const QStringList tk = tokenize( lc );
    auto hasToken = [&tk]( const QString& t ) { return tk.contains(t); };
    if ( lc.contains(QStringLiteral("rel")) ||
	 lc.contains(QStringLiteral("error")) ||
	 lc.contains(QStringLiteral("diff")) )
    {
	if ( kind==0 || kind==2 || kind==3 )
	    return -1;	// relative / residual logs are not absolute properties
    }
    switch ( kind )
    {
      case 0:
      {
	int sc = -1;
	if ( lc.contains(QStringLiteral("impedance")) ||
	     lc.contains(QStringLiteral("阻抗")) )
	    sc = 10;
	if ( hasToken(QStringLiteral("ai")) || hasToken(QStringLiteral("imp")) )
	    sc = std::max( sc, 8 );
	if ( lc.contains(QStringLiteral("acoustic")) &&
	     hasToken(QStringLiteral("impedance")) )
	    sc = std::max( sc, 12 );
	return sc;
      }
      case 1:
      {
	int sc = -1;
	if ( lc.contains(QStringLiteral("density")) ||
	     lc.contains(QStringLiteral("密度")) )
	    sc = 10;
	if ( hasToken(QStringLiteral("rhob")) || hasToken(QStringLiteral("rho")) ||
	     hasToken(QStringLiteral("den")) )
	    sc = std::max( sc, 8 );
	if ( lc.contains(QStringLiteral("bulk")) &&
	     lc.contains(QStringLiteral("density")) )
	    sc = std::max( sc, 12 );
	return sc;
      }
      case 2:
      {
	int sc = -1;
	if ( hasToken(QStringLiteral("vp")) )
	    sc = 10;
	if ( lc.contains(QStringLiteral("p-velocity")) ||
	     lc.contains(QStringLiteral("p-wave")) ||
	     lc.contains(QStringLiteral("p velocity")) ||
	     lc.contains(QStringLiteral("纵波速度")) )
	    sc = std::max( sc, 11 );
	if ( hasToken(QStringLiteral("pvel")) )
	    sc = std::max( sc, 9 );
	if ( hasToken(QStringLiteral("bli")) )
	    sc -= 3;	// prefer raw logs over modeled low-frequency logs
	if ( lc.contains(QStringLiteral("impedance")) ||
	     lc.contains(QStringLiteral("ratio")) )
	    sc = -1;
	return sc;
      }
      case 3:
      {
	int sc = -1;
	if ( hasToken(QStringLiteral("vs")) )
	    sc = 10;
	if ( lc.contains(QStringLiteral("s-velocity")) ||
	     lc.contains(QStringLiteral("s-wave")) ||
	     lc.contains(QStringLiteral("shear")) ||
	     lc.contains(QStringLiteral("横波速度")) )
	    sc = std::max( sc, 11 );
	if ( hasToken(QStringLiteral("svel")) )
	    sc = std::max( sc, 9 );
	if ( hasToken(QStringLiteral("bli")) )
	    sc -= 3;
	if ( lc.contains(QStringLiteral("impedance")) ||
	     lc.contains(QStringLiteral("ratio")) )
	    sc = -1;
	return sc;
      }
      case 4:
      {
	int sc = -1;
	if ( lc.contains(QStringLiteral("sonic")) ||
	     lc.contains(QStringLiteral("acoustic")) )
	    sc = 9;
	if ( lc.contains(QStringLiteral("dt")) ||
	     lc.contains(QStringLiteral("时差")) )
	    sc = std::max( sc, 7 );
	if ( lc.contains(QStringLiteral("shear")) )
	    sc = -1;
	return sc;
      }
      default: break;
    }
    return -1;
}

static const Well::Log* pickLog( const Well::LogSet& logs, int kind,
				 QString& usedName )
{
    const Well::Log* best = nullptr;
    int bestsc = 0;
    for ( int i=0; i<logs.size(); i++ )
    {
	const Well::Log& lg = logs.getLogByIdx( i );
	if ( lg.isEmpty() )
	    continue;
	const int sc = scoreLog( lg, kind );
	if ( sc>bestsc )
	{
	    bestsc = sc;
	    best = &lg;
	    usedName = QString::fromLocal8Bit( lg.name().buf() );
	}
    }
    return best;
}

static bool openWell( const QString& wellname, WellAccess& wa, QString& err )
{
    PtrMan<IOObj> ioobj = Well::findIOObj( wellname.toLocal8Bit().constData(),
					   nullptr );
    if ( !ioobj )
    {
	err = QStringLiteral("找不到井对象：%1").arg( wellname );
	return false;
    }
    const MultiID mid = ioobj->key();
    Well::LoadReqs reqs = Well::LoadReqs::All();
    reqs.add( Well::Inf ).add( Well::Trck ).add( Well::D2T ).add( Well::Logs );
    wa.wd = Well::MGR().get( mid, reqs );
    if ( !wa.wd )
    {
	err = QStringLiteral("无法加载井数据：%1").arg( wellname );
	return false;
    }
    wa.trck = &wa.wd->track();
    if ( wa.trck->isEmpty() )
    {
	err = QStringLiteral("井 %1 缺少轨迹 (Track)").arg( wellname );
	return false;
    }
    wa.d2t = wa.wd->d2TModel();
    if ( !wa.d2t || wa.d2t->isEmpty() )
    {
	err = QStringLiteral("井 %1 缺少时深模型 (D2T)，无法做井震标定").arg(wellname);
	return false;
    }
    wa.coord = wa.wd->surfaceCoord();
    if ( wa.coord.isUdf() )
    {
	err = QStringLiteral("井 %1 缺少地面坐标").arg( wellname );
	return false;
    }
    const BinID bid = SI().transform( wa.coord );
    wa.inl = bid.inl();
    wa.crl = bid.crl();

    // Optional external time-domain AI table (e.g. Jason TimeAlignedWells).
    // Format: plain text, one "TWT_ms  AI" per line; '#' comments allowed.
    // Two ways to specify, checked in order:
    //   (1) OD_GEODEVKIT_INV_AI_TWT_DIR : a directory containing one file per
    //       well named "<wellname>_ai.txt". This is the correct way when
    //       multiple wells feed the low-frequency model -- each well then
    //       uses ITS OWN time-domain AI instead of a shared one.
    //   (2) OD_GEODEVKIT_INV_AI_TWT_FILE : a single file, applied ONLY to the
    //       well named by OD_GEODEVKIT_INV_WELL (legacy single-well behaviour).
    {
	QString aifile;
	const QByteArray tdir = qgetenv("OD_GEODEVKIT_INV_AI_TWT_DIR");
	if ( !tdir.isEmpty() )
	{
	    const QString cand = QDir(QString::fromLocal8Bit(tdir.constData()))
				 .filePath( wellname + QStringLiteral("_ai.txt") );
	    if ( QFile::exists(cand) )
		aifile = cand;
	}
	if ( aifile.isEmpty() )
	{
	    const QByteArray tfa = qgetenv("OD_GEODEVKIT_INV_AI_TWT_FILE");
	    const QByteArray wenv = qgetenv("OD_GEODEVKIT_INV_WELL");
	    if ( !tfa.isEmpty() &&
		 (wenv.isEmpty() || wellname==QString::fromLocal8Bit(wenv.constData())) )
		aifile = QString::fromLocal8Bit( tfa.constData() );
	}
	if ( !aifile.isEmpty() )
	{
	    QFile fin( aifile );
	    if ( fin.open(QIODevice::ReadOnly | QIODevice::Text) )
	    {
		while ( !fin.atEnd() )
		{
		    const QByteArray line = fin.readLine().trimmed();
		    if ( line.isEmpty() || line.startsWith('#') )
			continue;
		    const QList<QByteArray> f = line.split('\t');
		    bool ok1=false, ok2=false;
		    const double t = f.value(0).toDouble(&ok1);
		    const float  a = f.value(1).toFloat(&ok2);
		    if ( ok1 && ok2 && a>0.f && !mIsUdf(a) )
		    {
			wa.twtai_t.push_back( t );
			wa.twtai_v.push_back( a );
		    }
		}
		fin.close();
		wa.twtai_ok = !wa.twtai_t.empty();
	    }
	}
    }

    const Well::LogSet& logs = wa.wd->logs();
    for ( int i=0; i<logs.size(); i++ )
	wa.allLogNames.append(
	    QString::fromLocal8Bit( logs.getLogByIdx(i).name().buf() ) );

    QString nmAi, nmRho, nmVp, nmVs, nmSonic;
    wa.ai = pickLog( logs, 0, nmAi );
    wa.rho = pickLog( logs, 1, nmRho );
    wa.vp = pickLog( logs, 2, nmVp );
    wa.vs = pickLog( logs, 3, nmVs );
    wa.sonic = pickLog( logs, 4, nmSonic );

    double mean = 0.0;
    if ( wa.ai && logMean(wa.ai,mean) )
    {
	if ( mean<1e5 && mean>1.0 )
	    wa.aiScale = 1000.0;	// g/cc * m/s  ->  kg/m3 * m/s
    }
    if ( wa.rho && logMean(wa.rho,mean) )
    {
	if ( mean<100.0 && mean>0.1 )
	    wa.rhoScale = 1000.0;	// g/cc -> kg/m3
    }
    if ( wa.vp && logMean(wa.vp,mean) )
    {
	if ( mean<50.0 && mean>0.01 )
	    wa.vpScale = 1000.0;	// km/s -> m/s
    }
    if ( wa.vs && logMean(wa.vs,mean) )
    {
	if ( mean<50.0 && mean>0.01 )
	    wa.vsScale = 1000.0;
    }

    if ( wa.ai && !wa.vp )
	wa.vp = nullptr;	// keep simple: Vp is optional

    if ( !wa.ai && wa.vp && wa.rho )
	wa.aiFromVpRho = true;

    if ( !wa.ai && !wa.aiFromVpRho )
    {
	err = QStringLiteral("井 %1 没有可用的 P 波阻抗 / (Vp+密度) 测井曲线；"
			     "可用曲线：%2")
		.arg( wellname )
		.arg( wa.allLogNames.isEmpty() ? QStringLiteral("无")
					       : wa.allLogNames.join(", ") );
	return false;
    }

    if ( wa.ai )	wa.logsFound << QStringLiteral("AI=%1").arg(nmAi);
    if ( wa.aiFromVpRho )
	wa.logsFound << QStringLiteral("AI=Vp*Rho(由测井计算)");
    if ( wa.rho )	wa.logsFound << QStringLiteral("Rho=%1").arg(nmRho);
    if ( wa.vp )	wa.logsFound << QStringLiteral("Vp=%1").arg(nmVp);
    if ( wa.vs )	wa.logsFound << QStringLiteral("Vs=%1").arg(nmVs);
    if ( wa.sonic )	wa.logsFound << QStringLiteral("Sonic=%1").arg(nmSonic);

    //---- 有效时间覆盖（D2T 与 AI 曲线的交集，秒） ---------------------
    const float d2tDah0 = wa.d2t->dah( 0 );
    const float d2tDah1 = wa.d2t->dah( wa.d2t->size()-1 );
    const float tD0 = wa.d2t->getTime( d2tDah0, *wa.trck );
    const float tD1 = wa.d2t->getTime( d2tDah1, *wa.trck );
    if ( mIsUdf(tD0) || mIsUdf(tD1) )
    {
	err = QStringLiteral("井 %1 时深模型时间范围无效").arg( wellname );
	return false;
    }
    double lo = std::min( (double)tD0, (double)tD1 );
    double hi = std::max( (double)tD0, (double)tD1 );

    auto restrictLog = [&]( const Well::Log* lg )
    {
	if ( !lg || lg->size()<2 )
	    return;
	const float md0 = lg->dah( 0 );
	const float md1 = lg->dah( lg->size()-1 );
	const float mdc0 = clampF( md0, d2tDah0, d2tDah1 );
	const float mdc1 = clampF( md1, d2tDah0, d2tDah1 );
	const float ta = wa.d2t->getTime( mdc0, *wa.trck );
	const float tb = wa.d2t->getTime( mdc1, *wa.trck );
	if ( mIsUdf(ta) || mIsUdf(tb) )
	    return;
	lo = std::max( lo, (double)std::min( ta, tb ) );
	hi = std::min( hi, (double)std::max( ta, tb ) );
    };
    if ( wa.ai )
	restrictLog( wa.ai );
    else
    {
	restrictLog( wa.vp );
	restrictLog( wa.rho );
    }
    if ( hi<=lo )
    {
	err = QStringLiteral("井 %1 的测井曲线与时深模型没有重叠的时间段")
		.arg( wellname );
	return false;
    }
    wa.coverT0 = lo;
    wa.coverT1 = hi;
    return true;
}

struct SampleVals
{
    float	ai = 0.f, vp = 0.f, vs = 0.f, rho = 0.f, ratio = 1.73f;
    bool	aiOk = false;
};

static float logValueAt( const Well::Log* lg, float dah, double scale )
{
    if ( !lg )
	return mUdf(float);
    const float v = lg->getValue( dah, true );
    if ( mIsUdf(v) )
	return mUdf(float);
    return (float)( (double)v * scale );
}

static void sampleAt( const WellAccess& wa, double twt, SampleVals& sv )
{
    sv = SampleVals();
    const float t = (float)clampD( twt, wa.coverT0, wa.coverT1 );
    const float dah = wa.d2t->getDah( t, *wa.trck );
    if ( mIsUdf(dah) )
	return;

    const float rho = logValueAt( wa.rho, dah, wa.rhoScale );
    const float vp = logValueAt( wa.vp, dah, wa.vpScale );
    const float vs = logValueAt( wa.vs, dah, wa.vsScale );
    float ai = logValueAt( wa.ai, dah, wa.aiScale );

    // Jason time-domain AI bypasses the D2T model entirely.
    if ( wa.twtai_ok )
    {
	const double tms = twt * 1000.0;
	const int n = (int)wa.twtai_t.size();
	if ( tms<=wa.twtai_t.front() )	    ai = wa.twtai_v.front();
	else if ( tms>=wa.twtai_t.back() )  ai = wa.twtai_v.back();
	else
	{
	    int lo=0, hi=n-1;
	    while ( hi-lo>1 )
	    {
		const int mid=(lo+hi)/2;
		if ( wa.twtai_t[mid]<=tms ) lo=mid; else hi=mid;
	    }
	    const double dt=wa.twtai_t[hi]-wa.twtai_t[lo];
	    const double w = dt>0.0 ? (tms-wa.twtai_t[lo])/dt : 0.0;
	    ai = (float)( (double)wa.twtai_v[lo]*(1.0-w)
			+ (double)wa.twtai_v[hi]*w );
	}
    }

    if ( wa.aiFromVpRho && !mIsUdf(vp) && !mIsUdf(rho) &&
	 vp>100.f && rho>100.f )
	ai = vp*rho;

    if ( mIsUdf(ai) && !mIsUdf(vp) && vp>100.f )
    {
	const double r = !mIsUdf(rho) && rho>100.f
		       ? (double)rho : 310.0*std::pow( (double)vp, 0.25 );
	ai = (float)( (double)vp * r );
    }
    if ( mIsUdf(ai) || ai<=0.f )
	return;

    sv.ai = ai;
    sv.aiOk = true;
    if ( !mIsUdf(rho) && rho>0.f )	sv.rho = rho;
    if ( !mIsUdf(vp) && vp>0.f )	sv.vp = vp;
    if ( !mIsUdf(vs) && vs>0.f )	sv.vs = vs;

    if ( sv.vp>100.f && sv.vs>100.f )
    {
	const float ratio = sv.vp/sv.vs;
	sv.ratio = ( ratio>=1.1f && ratio<=3.2f )
		 ? clampF( ratio, 1.2f, 2.8f ) : 1.73f;
    }
    else if ( sv.vp>100.f && sv.vs<=0.f )
    {
	sv.vs = sv.vp/1.73f;
	sv.ratio = 1.73f;
    }
}

static void computeRefl( const std::vector<float>& ai, std::vector<float>& refl )
{
    const int nz = (int)ai.size();
    refl.assign( nz, 0.f );
    for ( int i=0; i+1<nz; i++ )
    {
	const double a0 = std::max( (double)ai[i], 1.0 );
	const double a1 = std::max( (double)ai[i+1], 1.0 );
	refl[i] = (float)( (a1-a0)/(a1+a0) );
    }
}

static void fillGapsLinear( std::vector<float>& v, const std::vector<unsigned char>* mask )
{
    const int n = (int)v.size();
    int first = -1, last = -1;
    for ( int i=0; i<n; i++ )
    {
	const bool ok = mask ? ((*mask)[i]!=0) : !mIsUdf(v[i]);
	if ( ok )
	{
	    if ( first<0 ) first = i;
	    last = i;
	}
    }
    if ( first<0 )
	return;
    for ( int i=0; i<first; i++ )
	v[i] = v[first];
    for ( int i=last+1; i<n; i++ )
	v[i] = v[last];
    int prev = first;
    for ( int i=first+1; i<=last; i++ )
    {
	const bool ok = mask ? ((*mask)[i]!=0) : !mIsUdf(v[i]);
	if ( ok )
	{
	    if ( i-prev>1 )
	    {
		for ( int j=prev+1; j<i; j++ )
		{
		    const float f = (float)(j-prev)/(float)(i-prev);
		    v[j] = v[prev]*(1.f-f) + v[i]*f;
		}
	    }
	    prev = i;
	}
    }
}

static void smoothGauss( const std::vector<float>& in, float dt,
			 float smooth_ms, std::vector<float>& out )
{
    const int n = (int)in.size();
    out.resize( n );
    const float sigma = dt>0.f ? (smooth_ms/1000.f)/dt : 0.f;
    if ( sigma<0.5f )
    {
	out = in;
	return;
    }
    const int rad = std::max( 1, (int)std::ceil( 3.f*sigma ) );
    std::vector<float> ker( 2*rad+1 );
    double ksum = 0.0;
    for ( int j=-rad; j<=rad; j++ )
    {
	const double w = std::exp( -0.5*(double)j*(double)j /
				   ((double)sigma*(double)sigma) );
	ker[j+rad] = (float)w;
	ksum += w;
    }
    for ( auto& k : ker )
	k = (float)(k/ksum);
    for ( int i=0; i<n; i++ )
    {
	double acc = 0.0;
	for ( int j=-rad; j<=rad; j++ )
	{
	    int idx = i+j;
	    if ( idx<0 ) idx = 0;
	    if ( idx>=n ) idx = n-1;
	    acc += (double)ker[j+rad]*(double)in[idx];
	}
	out[i] = (float)acc;
    }
}


/*---------------- 地震体列举 / 几何信息 -------------------------------*/

static bool parseMid( const QString& keystr, MultiID& mid )
{
    return mid.fromString( keystr.toUtf8().constData() );
}

static bool verifyTimeVolume( const IOObj& ioobj, QString& err )
{
    SeisIOObjInfo info( ioobj );
    if ( !info.isOK() )
    {
	err = QStringLiteral("地震体不可用或不是有效数据集");
	return false;
    }
    if ( info.is2D() )
    {
	err = QStringLiteral("仅支持三维地震体（2D 测线不支持）");
	return false;
    }
    if ( !info.isTime() )
    {
	err = QStringLiteral("当前反演仅支持时间域 (TWT) 地震体");
	return false;
    }
    return true;
}


/*---------------- 线性方程组求解 --------------------------------------*/

static bool solveLinear( int n, std::vector<double>& A, std::vector<double>& b,
			 std::vector<double>& x )
{
    // A: n x n row-major, destroyed
    x.assign( n, 0.0 );
    for ( int col=0; col<n; col++ )
    {
	int piv = col;
	double best = std::fabs( A[(size_t)col*n + col] );
	for ( int r=col+1; r<n; r++ )
	{
	    const double v = std::fabs( A[(size_t)r*n + col] );
	    if ( v>best ) { best = v; piv = r; }
	}
	if ( best<1e-18 )
	    return false;
	if ( piv!=col )
	{
	    for ( int c=col; c<n; c++ )
		std::swap( A[(size_t)col*n+c], A[(size_t)piv*n+c] );
	    std::swap( b[col], b[piv] );
	}
	const double diag = A[(size_t)col*n + col];
	for ( int r=col+1; r<n; r++ )
	{
	    const double f = A[(size_t)r*n + col]/diag;
	    if ( f==0.0 )
		continue;
	    for ( int c=col; c<n; c++ )
		A[(size_t)r*n + c] -= f*A[(size_t)col*n + c];
	    b[r] -= f*b[col];
	}
    }
    for ( int r=n-1; r>=0; r-- )
    {
	double acc = b[r];
	for ( int c=r+1; c<n; c++ )
	    acc -= A[(size_t)r*n + c]*x[c];
	x[r] = acc/A[(size_t)r*n + r];
    }
    return true;
}


static bool choleskyFactor( int n, std::vector<double>& A )
{
    // 原位 Cholesky 分解，A 下三角存放 L（A = L·Lᵀ）
    for ( int i=0; i<n; i++ )
    {
	for ( int j=0; j<=i; j++ )
	{
	    double s = A[(size_t)i*n + j];
	    for ( int k=0; k<j; k++ )
		s -= A[(size_t)i*n + k]*A[(size_t)j*n + k];
	    if ( i==j )
	    {
		if ( !(s>0.0) || !std::isfinite(s) )
		    return false;
		A[(size_t)i*n + j] = std::sqrt( s );
	    }
	    else
		A[(size_t)i*n + j] = s/A[(size_t)j*n + j];
	}
    }
    return true;
}


static void choleskySolve( int n, const std::vector<double>& L,
			   const double* b, double* x )
{
    // 解 (L Lᵀ) x = b
    for ( int i=0; i<n; i++ )
    {
	double s = b[i];
	for ( int k=0; k<i; k++ )
	    s -= L[(size_t)i*n + k]*x[k];
	x[i] = s/L[(size_t)i*n + i];
    }
    for ( int i=n-1; i>=0; i-- )
    {
	double s = x[i];
	for ( int k=i+1; k<n; k++ )
	    s -= L[(size_t)k*n + i]*x[k];
	x[i] = s/L[(size_t)i*n + i];
    }
}


/*! 零相位低通滤波（频率域 Butterworth 幅度响应），用于趋势滤波与
    Preserve Input Low Frequencies 的高低频分离。 */
static void lowPassTrace( const float* in, int n, double dt, double cutoffHz,
			  std::vector<float>& out )
{
    out.resize( (size_t)n );
    if ( n<2 || cutoffHz<=0.0 || dt<=0.0 )
    {
	for ( int i=0; i<n; i++ )
	    out[(size_t)i] = in[i];
	return;
    }
    const int N = nextPow2( 2*n );
    std::vector<std::complex<float>> a( N, std::complex<float>(0.f,0.f) );
    for ( int i=0; i<n; i++ )
	a[i] = std::complex<float>( in[i], 0.f );
    fftRadix2( a, false );
    for ( int k=0; k<N; k++ )
    {
	const int kk = k<=N/2 ? k : N-k;
	const double f = (double)kk/((double)N*dt);
	const double r = f/cutoffHz;
	const double h = 1.0/std::sqrt( 1.0 + std::pow(r, 8.0) );
	a[k] *= (float)h;
    }
    fftRadix2( a, true );
    for ( int i=0; i<n; i++ )
	out[(size_t)i] = a[i].real();
}


/*---------------- 单道反演 --------------------------------------------*/

static void softThreshold( float v, float tau, float& out )
{
    if ( v>tau )	out = v-tau;
    else if ( v < -tau )	out = v+tau;
    else		out = 0.f;
}

static void invertTraceFISTA( const WaveletOp& op, const std::vector<float>& d,
			      float noise_factor, int niter,
			      std::vector<float>& r,
			      std::vector<std::complex<float>>& buf,
			      std::vector<float>& ftmp,
			      std::vector<float>& grad,
			      std::vector<float>& y,
			      std::vector<float>& xnew,
			      std::vector<float>& bt )
{
    const int nz = op.nz;
    r.assign( nz, 0.f );
    y.assign( nz, 0.f );
    xnew.assign( nz, 0.f );
    grad.assign( nz, 0.f );
    ftmp.assign( nz, 0.f );
    bt.assign( nz, 0.f );

    // b = C^T d
    op.apply( d.data(), bt.data(), true, buf );
    float bmax = 0.f;
    for ( float v : bt )
	bmax = std::max( bmax, std::fabs(v) );
    const float nf = noise_factor>1e-6f ? noise_factor : 1e-6f;
    const float tau = nf*bmax;
    const float step = op.norm2>0.f ? 1.f/op.norm2 : 0.f;

    double t = 1.0;
    for ( int it=0; it<niter; it++ )
    {
	// grad = C^T (C y - d)
	op.apply( y.data(), ftmp.data(), false, buf );
	for ( int k=0; k<nz; k++ )
	    ftmp[k] -= d[k];
	op.apply( ftmp.data(), grad.data(), true, buf );
	for ( int k=0; k<nz; k++ )
	{
	    const float z = y[k] - step*grad[k];
	    softThreshold( z, step*tau, xnew[k] );
	}
	const double tnew = 0.5*(1.0 + std::sqrt( 1.0 + 4.0*t*t ));
	const float beta = (float)( (t-1.0)/tnew );
	for ( int k=0; k<nz; k++ )
	    y[k] = xnew[k] + beta*( xnew[k]-r[k] );
	r.swap( xnew );
	t = tnew;
    }
}

static void invertTraceWiener( const WaveletOp& op, const std::vector<float>& d,
			       float noise_factor, std::vector<float>& r,
			       std::vector<std::complex<float>>& buf )
{
    const int nz = op.nz;
    r.assign( nz, 0.f );
    buf.resize( op.N );
    for ( int i=0; i<op.N; i++ )
	buf[i] = std::complex<float>( i<nz ? d[i] : 0.f, 0.f );
    fftRadix2( buf, false );
    const float nf = noise_factor>1e-6f ? noise_factor : 1e-6f;
    const float eps = nf*op.norm2;
    for ( int i=0; i<op.N; i++ )
    {
	const float p = std::norm( op.Wf[i] );
	buf[i] = std::conj( op.Wf[i] ) * buf[i] / ( p + eps );
    }
    fftRadix2( buf, true );
    for ( int i=0; i<nz; i++ )
	r[i] = buf[i].real();
}

static float sampleTrcAt( const SeisTrc& trc, double t, double tstart,
			  double tstep )
{
    const int n = trc.size();
    if ( n<1 || tstep<=0.0 )
	return 0.f;
    const double pos = (t - tstart)/tstep;
    if ( pos < -1e-4 || pos > (double)(n-1)+1e-4 )
	return 0.f;
    const double pc = clampD( pos, 0.0, (double)(n-1) );
    const int i0 = std::min( n-1, (int)std::floor( pc+1e-9 ) );
    const int i1 = std::min( n-1, i0+1 );
    const float f = (float)( pc - (double)i0 );
    const float v0 = trc.get( i0, 0 );
    const float v1 = trc.get( i1, 0 );
    return v0 + (v1-v0)*f;
}

} // anonymous namespace


/*=======================================================================
 公开接口
=======================================================================*/

void GeoDevInv::listSeismicVolumes( std::vector<std::pair<QString,QString>>& out )
{
    out.clear();
    const IOObjContext ctxt( uiSeisSel::ioContext( Seis::Vol, true ) );
    const IODir iodir( ctxt.getSelKey() );
    if ( iodir.isBad() )
	return;
    const IODirEntryList entries( iodir, ctxt );
    for ( int idx=0; idx<entries.size(); idx++ )
    {
	const IOObj* ioobj = entries[idx]->ioobj_;
	if ( !ioobj || !ioobj->isUserSelectable() )
	    continue;
	SeisIOObjInfo info( *ioobj );
	if ( !info.isOK() || info.is2D() || !info.isTime() )
	    continue;
	TrcKeyZSampling tkzs;
	if ( !info.getRanges(tkzs) )
	    continue;
	if ( tkzs.nrInl()<1 || tkzs.nrCrl()<1 || tkzs.nrZ()<1 )
	    continue;
	out.push_back( std::make_pair(
	    QString::fromLatin1( ioobj->name().buf() ),
	    QString::fromUtf8( ioobj->key().toString().buf() ) ) );
    }
}


void GeoDevInv::listWellNames( QStringList& out )
{
    out.clear();
    BufferStringSet nms;
    Well::Man::getWellNames( nms, false );
    for ( int i=0; i<nms.size(); i++ )
	out.append( QString::fromLocal8Bit( nms.get(i).buf() ) );
    out.sort( Qt::CaseInsensitive );
}


bool GeoDevInv::getWellLocation( const QString& wellname, double& x, double& y,
				 int& inl, int& crl, QString& err )
{
    WellAccess wa;
    if ( !openWell( wellname, wa, err ) )
	return false;
    x = wa.coord.x_;
    y = wa.coord.y_;
    inl = wa.inl;
    crl = wa.crl;
    return true;
}


bool GeoDevInv::getSeismicInfo( const QString& seikey,
				double& z0, double& z1, double& dz,
				int& inl0, int& inl1, int& inlstep,
				int& crl0, int& crl1, int& crlstep,
				QString& err )
{
    MultiID mid;
    if ( !parseMid(seikey, mid) )
    {
	err = QStringLiteral("无效的地震体标识 (MultiID)");
	return false;
    }
    PtrMan<IOObj> ioobj = IOM().get( mid );
    if ( !ioobj )
    {
	err = QStringLiteral("工区数据库中找不到该地震体");
	return false;
    }
    if ( !verifyTimeVolume(*ioobj, err) )
	return false;
    SeisIOObjInfo info( *ioobj );
    TrcKeyZSampling tkzs;
    if ( !info.getRanges(tkzs) )
    {
	err = QStringLiteral("无法读取地震体范围");
	return false;
    }
    const StepInterval<int> inlrg = tkzs.hsamp_.inlRange();
    const StepInterval<int> crlrg = tkzs.hsamp_.crlRange();
    inl0 = inlrg.start_;
    inl1 = inlrg.stop_;
    inlstep = inlrg.step_>0 ? inlrg.step_ : 1;
    crl0 = crlrg.start_;
    crl1 = crlrg.stop_;
    crlstep = crlrg.step_>0 ? crlrg.step_ : 1;
    z0 = tkzs.zsamp_.start_;
    z1 = tkzs.zsamp_.stop_;
    dz = tkzs.zsamp_.step_;
    if ( dz<=0.0 && tkzs.nrZ()>1 )
	dz = (z1-z0)/(double)(tkzs.nrZ()-1);
    if ( dz<=0.0 )
    {
	err = QStringLiteral("地震体 Z 采样间隔无效");
	return false;
    }
    // 防御：若某构建/格式把时间以毫秒存放（dz 约 2~16），统一成秒
    if ( dz>0.1 || std::fabs(z0)>100.0 )
    {
	z0 /= 1000.0;
	z1 /= 1000.0;
	dz /= 1000.0;
    }
    return true;
}


bool GeoDevInv::loadWellLogs( const QString& wellname, const Grid3D& grid,
			      WellProfile& prof, QString& err )
{
    prof = WellProfile();
    prof.name = wellname;
    prof.dt = grid.dt;
    const int nz = grid.nz;
    if ( nz<2 )
    {
	err = QStringLiteral("网格 Z 样点数过小");
	return false;
    }
    WellAccess wa;
    if ( !openWell( wellname, wa, err ) )
	return false;

    prof.x = wa.coord.x_;
    prof.y = wa.coord.y_;
    prof.inl = wa.inl;
    prof.crl = wa.crl;
    prof.logsFound = wa.logsFound;

    prof.time.resize( nz );
    prof.ai.resize( nz );
    prof.vp.resize( nz );
    prof.vs.resize( nz );
    prof.rho.resize( nz );
    prof.ratio.assign( nz, 1.73f );
    std::vector<unsigned char> valid( nz, 0 );
    for ( int k=0; k<nz; k++ )
    {
	const double t = (double)grid.t0 + (double)k*(double)grid.dt;
	prof.time[k] = (float)t;
	SampleVals sv;
	sampleAt( wa, t, sv );
	if ( !sv.aiOk )
	    continue;
	valid[k] = 1;
	prof.ai[k] = sv.ai;
	prof.vp[k] = sv.vp;
	prof.vs[k] = sv.vs;
	prof.rho[k] = sv.rho;
	prof.ratio[k] = sv.ratio;
    }
    int nvalid = 0;
    for ( auto b : valid )
	nvalid += b ? 1 : 0;
    if ( nvalid<2 )
    {
	err = QStringLiteral("井 %1 在给定时间窗内没有有效的阻抗数据").arg(wellname);
	return false;
    }
    fillGapsLinear( prof.ai, &valid );
    fillGapsLinear( prof.vp, &valid );
    fillGapsLinear( prof.vs, &valid );
    fillGapsLinear( prof.rho, &valid );
    fillGapsLinear( prof.ratio, &valid );
    computeRefl( prof.ai, prof.refl );
    prof.ok = true;
    return true;
}


bool GeoDevInv::buildWellTie( const QString& wellname, const QString& seikey,
			      float tmin, float tmax, int wlen, int maxlag,
			      double damping, WellProfile& prof, QString& report )
{
    prof = WellProfile();
    prof.name = wellname;

    double sz0 = 0., sz1 = 0., sdz = 0.;
    int inl0 = 0, inl1 = 0, inls = 1, crl0 = 0, crl1 = 0, crls = 1;
    QString err;
    if ( !getSeismicInfo( seikey, sz0, sz1, sdz,
			  inl0, inl1, inls, crl0, crl1, crls, err ) )
    {
	report = QStringLiteral("地震体检查失败：%1").arg( err );
	return false;
    }

    WellAccess wa;
    if ( !openWell( wellname, wa, err ) )
    {
	report = err;
	return false;
    }

    const int L = std::max( 5, wlen );
    const double dt = sdz;
    prof.dt = (float)dt;

    //---- 标定时间窗：用户时间窗 ∩ 测井与 D2T 有效覆盖，并对齐地震网格 --
    const double tA = std::max( (double)tmin, wa.coverT0 );
    const double tB = std::min( (double)tmax, wa.coverT1 );
    int k0 = (int)std::ceil( (tA - sz0)/dt - 1e-4 );
    int k1 = (int)std::floor( (tB - sz0)/dt + 1e-4 );
    k0 = std::max( k0, 0 );
    const int kzmax = (int)std::floor( (sz1 - sz0)/dt + 0.5 );
    k1 = std::min( k1, kzmax );
    const int nz = k1-k0+1;
    if ( nz < std::max( L*2, 24 ) )
    {
	report = QStringLiteral("标定时间窗过短：井 %1 有效覆盖 %2~%3 s，"
				"所选窗 %4~%5 s，仅剩 %6 个采样点 (子波长度 %7)")
		.arg( wellname )
		.arg( wa.coverT0, 0, 'f', 3 ).arg( wa.coverT1, 0, 'f', 3 )
		.arg( tmin, 0, 'f', 3 ).arg( tmax, 0, 'f', 3 )
		.arg( nz ).arg( L );
	return false;
    }
    const double tstart = sz0 + k0*dt;

    //---- 采样测井曲线 ----------------------------------------------
    prof.time.resize( nz );
    prof.ai.resize( nz );
    prof.vp.resize( nz );
    prof.vs.resize( nz );
    prof.rho.resize( nz );
    prof.ratio.assign( nz, 1.73f );
    std::vector<unsigned char> valid( nz, 0 );
    for ( int k=0; k<nz; k++ )
    {
	const double t = tstart + k*dt;
	prof.time[k] = (float)t;
	SampleVals sv;
	sampleAt( wa, t, sv );
	if ( !sv.aiOk )
	    continue;
	valid[k] = 1;
	prof.ai[k] = sv.ai;
	prof.vp[k] = sv.vp;
	prof.vs[k] = sv.vs;
	prof.rho[k] = sv.rho;
	prof.ratio[k] = sv.ratio;
    }
    int nvalid = 0;
    for ( auto b : valid )
	nvalid += b ? 1 : 0;
    if ( nvalid < std::max( L, 24 ) )
    {
	report = QStringLiteral("有效测井采样过少（%1 / %2）").arg(nvalid).arg(nz);
	return false;
    }
    fillGapsLinear( prof.ai, &valid );
    fillGapsLinear( prof.vp, &valid );
    fillGapsLinear( prof.vs, &valid );
    fillGapsLinear( prof.rho, &valid );
    fillGapsLinear( prof.ratio, &valid );
    prof.logsFound = wa.logsFound;
    prof.x = wa.coord.x_;
    prof.y = wa.coord.y_;
    prof.inl = wa.inl;
    prof.crl = wa.crl;
    prof.shift_ms = 0.f;
    prof.corr = 0.f;
    prof.peak_freq = 0.f;

    computeRefl( prof.ai, prof.refl );

    //---- 读取井旁地震道 --------------------------------------------
    MultiID mid;
    if ( !parseMid(seikey, mid) )
    {
	report = QStringLiteral("无效地震体标识");
	return false;
    }
    SeisTrcReader rdr( mid, Seis::Vol );
    rdr.forceFloatData();
    if ( !rdr.prepareWork() )
    {
	report = QStringLiteral("无法打开地震体读取器");
	return false;
    }
    // P1: 井旁多道平均（对标 Jason 的 7 道井旁平均，降噪提高标定相关）
    // 环境变量 OD_GEODEVKIT_INV_TIE_NTR 控制参与平均的道数(奇数,默认1=单道兼容)。
    // 以井位为中心取 radius=(NTR-1)/2 个 bin 邻域内的所有有效道做算术平均。
    int ntie = 1;
    {
	const QByteArray ev = qgetenv( "OD_GEODEVKIT_INV_TIE_NTR" );
	if ( !ev.isEmpty() )
	{
	    bool ok = false;
	    const int v = ev.toInt( &ok );
	    if ( ok && v>=1 ) ntie = ( v%2==1 ) ? v : v+1;
	}
    }
    const int rad = (ntie-1)/2;
    std::vector<float> seis( nz, 0.f );
    int nfound = 0;
    {
	SeisTrc trc;
	while ( rdr.get(trc) )
	{
	    const BinID bid = trc.info().binID();
	    if ( abs(bid.inl()-wa.inl)>rad*inls || abs(bid.crl()-wa.crl)>rad*crls )
		continue;
	    const double st = trc.info().sampling_.start_;
	    const double sdt = trc.info().sampling_.step_;
	    for ( int k=0; k<nz; k++ )
		seis[k] += (float)sampleTrcAt( trc, tstart+k*dt, st, sdt );
	    nfound++;
	}
    }
    if ( !nfound )
    {
	report = QStringLiteral("地震体中找不到井位 (inline=%1, xline=%2) 的地震道")
		.arg( wa.inl ).arg( wa.crl );
	return false;
    }
    for ( int k=0; k<nz; k++ )
	seis[k] /= (float)nfound;
    report = QStringLiteral("井旁道：以 (%1,%2) 为中心平均 %3 道 (半径 %4 bin)")
	    .arg( wa.inl ).arg( wa.crl ).arg( nfound ).arg( rad );
    prof.seis = seis;

    //---- 子波提取：时移搜索 + 正则化最小二乘 ------------------------
    std::vector<float> bestW;
    double bestCorr = -2.0;
    int bestShift = 0;
    std::vector<float> bestSyn( nz, 0.f );

    for ( int s=-maxlag; s<=maxlag; s++ )
    {
	const int nlo = std::max( 0, s + L - 1 );
	const int nhi = std::min( nz - 1, nz - 1 + s );
	if ( nhi - nlo + 1 < std::max( 2*L, 16 ) )
	    continue;

	std::vector<double> A( (size_t)L*L, 0.0 );
	std::vector<double> b( L, 0.0 );
	for ( int n=nlo; n<=nhi; n++ )
	{
	    const double dv = (double)seis[n];
	    for ( int j=0; j<L; j++ )
	    {
		const int rjIdx = n - s - j;
		const double rj = ( rjIdx>=0 && rjIdx<nz )
				? (double)prof.refl[rjIdx] : 0.0;
		b[j] += rj*dv;
		for ( int k=0; k<=j; k++ )
		{
		    const int rkIdx = n - s - k;
		    const double rk = ( rkIdx>=0 && rkIdx<nz )
				    ? (double)prof.refl[rkIdx] : 0.0;
		    A[(size_t)j*L + k] += rj*rk;
		}
	    }
	}
	double tr = 0.0;
	for ( int j=0; j<L; j++ )
	    tr += A[(size_t)j*L + j];
	if ( tr<=0.0 )
	    continue;
	const double damp = std::max( damping, 1e-6 )*tr/(double)L;
	for ( int j=0; j<L; j++ )
	{
	    A[(size_t)j*L + j] += damp;
	    for ( int k=0; k<j; k++ )
		A[(size_t)k*L + j] = A[(size_t)j*L + k];
	}
	std::vector<double> w;
	if ( !solveLinear( L, A, b, w ) )
	    continue;

	// 合成记录与相关系数
	std::vector<float> syn( nz, 0.f );
	for ( int n=nlo; n<=nhi; n++ )
	{
	    double acc = 0.0;
	    for ( int j=0; j<L; j++ )
	    {
		const int rjIdx = n - s - j;
		if ( rjIdx>=0 && rjIdx<nz )
		    acc += w[j]*(double)prof.refl[rjIdx];
	    }
	    syn[n] = (float)acc;
	}
	double sx=0, sy=0, sxx=0, syy=0, sxy=0;
	const int cnt = nhi-nlo+1;
	for ( int n=nlo; n<=nhi; n++ )
	{
	    const double x = (double)syn[n];
	    const double y = (double)seis[n];
	    sx += x; sy += y; sxx += x*x; syy += y*y; sxy += x*y;
	}
	const double varx = sxx - sx*sx/(double)cnt;
	const double vary = syy - sy*sy/(double)cnt;
	if ( varx<=0.0 || vary<=0.0 )
	    continue;
	const double corr = (sxy - sx*sy/(double)cnt) /
			    std::sqrt( varx*vary );
	if ( corr>bestCorr )
	{
	    bestCorr = corr;
	    bestShift = s;
	    bestW.resize( L );
	    for ( int j=0; j<L; j++ )
		bestW[j] = (float)w[j];
	    bestSyn = syn;
	}
    }

    if ( bestW.empty() )
    {
	report = QStringLiteral("子波提取失败：测井反射系数或井旁地震道能量为零");
	return false;
    }

    // 完整长度合成记录（含边缘外推）
    std::vector<float> synFull( nz, 0.f );
    for ( int n=0; n<nz; n++ )
    {
	double acc = 0.0;
	for ( int j=0; j<L; j++ )
	{
	    const int rjIdx = n - bestShift - j;
	    if ( rjIdx>=0 && rjIdx<nz )
		acc += (double)bestW[j]*(double)prof.refl[rjIdx];
	}
	synFull[n] = (float)acc;
    }

    prof.wavelet = bestW;
    prof.syn = synFull;
    prof.corr = (float)bestCorr;
    prof.shift_ms = (float)((double)bestShift*dt*1000.0);

    // P1 诊断：dump 标定信号供离线分析（time/seis/refl/syn/wavelet）
    {
	const QByteArray dumpDir = qgetenv( "OD_GEODEVKIT_INV_TIE_DUMP" );
	if ( !dumpDir.isEmpty() )
	{
	    const QString base = QString::fromLocal8Bit( dumpDir.constData() )
			       + QStringLiteral("/tie_dump_") + wellname;
	    auto dumpVec = [&base]( const char* suffix, const std::vector<float>& v )
	    {
		QFile f( QString(base) + QString::fromLatin1(suffix) );
		if ( f.open(QIODevice::WriteOnly|QIODevice::Text) )
		{
		    QTextStream ts(&f);
		    for ( float x : v ) ts << QString::number(x,'g',8) << "\n";
		}
	    };
	    dumpVec( "_time.txt", prof.time );
	    dumpVec( "_seis.txt", prof.seis );
	    dumpVec( "_refl.txt", prof.refl );
	    dumpVec( "_syn.txt",  prof.syn );
	    dumpVec( "_wavelet.txt", bestW );
	}
    }

    // 子波主频（零填充 FFT 幅度谱）
    {
	const int NF = 1024;
	double bestAmp = -1.0;
	int bestK = 0;
	for ( int k=1; k<=NF/2; k++ )
	{
	    double re = 0.0, im = 0.0;
	    for ( int j=0; j<L; j++ )
	    {
		const double ang = 2.0*PI*(double)k*(double)j/(double)NF;
		re += (double)bestW[j]*std::cos( ang );
		im -= (double)bestW[j]*std::sin( ang );
	    }
	    const double amp = re*re + im*im;
	    if ( amp>bestAmp )
	    {
		bestAmp = amp;
		bestK = k;
	    }
	}
	prof.peak_freq = (float)((double)bestK/((double)NF*dt));
    }

    prof.ok = true;

    QString rpt;
    rpt += QStringLiteral("井震标定结果\n");
    rpt += QStringLiteral("  井：%1  (inline=%2, xline=%3, x=%4, y=%5)\n")
		.arg( wellname ).arg( wa.inl ).arg( wa.crl )
		.arg( wa.coord.x_, 0, 'f', 1 ).arg( wa.coord.y_, 0, 'f', 1 );
    rpt += QStringLiteral("  地震体：%1\n").arg( seikey );
    rpt += QStringLiteral("  测井曲线：%1\n").arg( wa.logsFound.join(", ") );
    rpt += QStringLiteral("  标定窗口：%1 ~ %2 s，dt=%3 ms，%4 样点\n")
		.arg( tstart, 0, 'f', 3 )
		.arg( tstart+(nz-1)*dt, 0, 'f', 3 )
		.arg( dt*1000.0, 0, 'f', 2 ).arg( nz );
    rpt += QStringLiteral("  子波长度：%1 点，时移搜索 ±%2 样点，阻尼 %3\n")
		.arg( L ).arg( maxlag ).arg( damping, 0, 'f', 4 );
    rpt += QStringLiteral("  提取时移：%1 ms，主频：%2 Hz\n")
		.arg( prof.shift_ms, 0, 'f', 2 )
		.arg( prof.peak_freq, 0, 'f', 1 );
    rpt += QStringLiteral("  合成记录相关系数：%1（%2 样点有效）\n")
		.arg( prof.corr, 0, 'f', 4 ).arg( nvalid );
    rpt += QStringLiteral("  子波样点：");
    for ( int j=0; j<L; j++ )
    {
	if ( j>0 ) rpt += QStringLiteral(", ");
	rpt += QString::number( bestW[j], 'g', 5 );
    }
    rpt += QStringLiteral("\n");
    report = rpt;
    return true;
}


bool GeoDevInv::buildLowFreqModel( const Grid3D& grid,
				   const QStringList& wellnames,
				   float smooth_ms, double idw_power,
				   LowFreqModel& model, QString& report )
{
    model = LowFreqModel();
    if ( wellnames.isEmpty() )
    {
	report = QStringLiteral("低频模型：没有可用井");
	return false;
    }
    if ( grid.ninl()<1 || grid.ncrl()<1 || grid.nz<2 )
    {
	report = QStringLiteral("低频模型：网格无效");
	return false;
    }
    QElapsedTimer tm;
    tm.start();

    struct WellProf
    {
	QString			name;
	double			x = 0., y = 0.;
	int				inl = 0, crl = 0;
	std::vector<float>	lnai;
	std::vector<float>	ratio;
	QString			logs;
	double			aiMean = 0.;
	float			ratioMin = 0.f, ratioMax = 0.f;
    };
    std::vector<WellProf> wps;
    QStringList skipped;
    for ( const QString& wn : wellnames )
    {
	WellProfile p;
	QString err;
	if ( !loadWellLogs( wn, grid, p, err ) )
	{
	    skipped.append( QStringLiteral("%1(%2)").arg(wn).arg(err) );
	    continue;
	}
	WellProf wp;
	wp.name = wn;
	wp.x = p.x; wp.y = p.y;
	wp.inl = p.inl; wp.crl = p.crl;
	wp.logs = p.logsFound.join(QStringLiteral(", "));
	double aiSum = 0.0;
	float rmn = 1e30f, rmx = -1e30f;
	for ( int k=0; k<grid.nz; k++ )
	{
	    aiSum += (double)p.ai[k];
	    rmn = std::min( rmn, p.ratio[k] );
	    rmx = std::max( rmx, p.ratio[k] );
	}
	wp.aiMean = aiSum/(double)grid.nz;
	wp.ratioMin = rmn;
	wp.ratioMax = rmx;
	std::vector<float> lnai( grid.nz );
	for ( int k=0; k<grid.nz; k++ )
	    lnai[k] = (float)std::log( std::max( (double)p.ai[k], 1.0 ) );
	smoothGauss( lnai, grid.dt, smooth_ms, wp.lnai );
	smoothGauss( p.ratio, grid.dt, smooth_ms, wp.ratio );
	wps.push_back( wp );
    }
    if ( wps.empty() )
    {
	report = QStringLiteral("低频模型：所有井读取失败：%1")
			.arg( skipped.join("; ") );
	return false;
    }

    const int ninl = grid.ninl();
    const int ncrl = grid.ncrl();
    const int nz = grid.nz;
    model.grid = grid;
    model.ln_ai.resize( grid.total() );
    model.vpvs.resize( grid.total() );

    const double pw = clampD( idw_power, 0.5, 6.0 );
    float lnMin = 1e30f, lnMax = -1e30f, rMin = 1e30f, rMax = -1e30f;
    for ( int il=0; il<ninl; il++ )
    {
	const int inl = grid.inl0 + il*grid.inlstep;
	for ( int ic=0; ic<ncrl; ic++ )
	{
	    const int crl = grid.crl0 + ic*grid.crlstep;
	    const Coord crd = SI().transform( BinID(inl,crl) );
	    std::vector<double> wts( wps.size(), 0.0 );
	    double wsum = 0.0;
	    for ( size_t iw=0; iw<wps.size(); iw++ )
	    {
		const double dx = crd.x_ - wps[iw].x;
		const double dy = crd.y_ - wps[iw].y;
		const double dist = std::sqrt( dx*dx + dy*dy );
		const double w = 1.0/std::pow( dist + 25.0, pw );
		wts[iw] = w;
		wsum += w;
	    }
	    if ( wsum<=0.0 )
		continue;
	    const size_t base = (size_t)( il*ncrl + ic )*(size_t)nz;
	    for ( int k=0; k<nz; k++ )
	    {
		double sla = 0.0, sr = 0.0;
		for ( size_t iw=0; iw<wps.size(); iw++ )
		{
		    const double w = wts[iw]/wsum;
		    sla += w*(double)wps[iw].lnai[k];
		    sr  += w*(double)wps[iw].ratio[k];
		}
		const float lna = (float)sla;
		const float r = clampF( (float)sr, 1.2f, 2.8f );
		model.ln_ai[base+k] = lna;
		model.vpvs[base+k] = r;
		lnMin = std::min( lnMin, lna );
		lnMax = std::max( lnMax, lna );
		rMin = std::min( rMin, r );
		rMax = std::max( rMax, r );
	    }
	}
    }
    model.ok = true;

    const double aiMin = std::exp( (double)lnMin );
    const double aiMax = std::exp( (double)lnMax );
    QString rpt;
    rpt += QStringLiteral("井控低频模型\n");
    rpt += QStringLiteral("  网格：inline %1..%2 step %3 (%4)，"
			  "xline %5..%6 step %7 (%8)，z %9 样点，dt=%10 ms\n")
		.arg( grid.inl0 ).arg( grid.inl1 ).arg( grid.inlstep ).arg( ninl )
		.arg( grid.crl0 ).arg( grid.crl1 ).arg( grid.crlstep ).arg( ncrl )
		.arg( nz ).arg( grid.dt*1000.f, 0, 'f', 2 );
    rpt += QStringLiteral("  参与井 (%1)：").arg( wps.size() );
    for ( size_t iw=0; iw<wps.size(); iw++ )
    {
	if ( iw>0 ) rpt += QStringLiteral(", ");
	rpt += QStringLiteral("%1 (inl=%2, crl=%3)")
		.arg( wps[iw].name ).arg( wps[iw].inl ).arg( wps[iw].crl );
    }
    rpt += QStringLiteral("\n");
    for ( size_t iw=0; iw<wps.size(); iw++ )
    {
	rpt += QStringLiteral("    %1: 平均 AI %2e6, Vp/Vs %3~%4, 曲线[%5]\n")
		.arg( wps[iw].name )
		.arg( wps[iw].aiMean/1e6, 0, 'f', 3 )
		.arg( wps[iw].ratioMin, 0, 'f', 3 )
		.arg( wps[iw].ratioMax, 0, 'f', 3 )
		.arg( wps[iw].logs );
    }
    if ( !skipped.isEmpty() )
	rpt += QStringLiteral("  跳过：%1\n").arg( skipped.join("; ") );
    rpt += QStringLiteral("  平滑：%1 ms（高斯），IDW 幂次：%2\n")
		.arg( smooth_ms, 0, 'f', 1 ).arg( pw, 0, 'f', 2 );
    rpt += QStringLiteral("  背景 ln(AI) 范围：%1 ~ %2（AI约 %3e6 ~ %4e6）\n")
		.arg( lnMin, 0, 'f', 3 ).arg( lnMax, 0, 'f', 3 )
		.arg( aiMin/1e6, 0, 'f', 3 ).arg( aiMax/1e6, 0, 'f', 3 );
    rpt += QStringLiteral("  背景 Vp/Vs 范围：%1 ~ %2\n")
		.arg( rMin, 0, 'f', 3 ).arg( rMax, 0, 'f', 3 );
    rpt += QStringLiteral("  耗时：%1 s\n").arg( tm.elapsed()/1000.0, 0, 'f', 2 );
    report = rpt;
    return true;
}


bool GeoDevInv::buildTrendCubeModel( const QString& cubekey, const Grid3D& grid,
				     LowFreqModel& model, QString& report )
{
    model = LowFreqModel();
    if ( grid.ninl()<1 || grid.ncrl()<1 || grid.nz<2 )
    {
	report = QStringLiteral("趋势体模型：网格无效");
	return false;
    }
    MultiID mid;
    if ( !parseMid(cubekey, mid) )
    {
	report = QStringLiteral("趋势体模型：无效地震体标识");
	return false;
    }
    PtrMan<IOObj> ioobj = IOM().get( mid );
    if ( !ioobj )
    {
	report = QStringLiteral("趋势体模型：工区数据库中找不到该数据集");
	return false;
    }
    QString err;
    if ( !verifyTimeVolume(*ioobj, err) )
    {
	report = QStringLiteral("趋势体模型：%1").arg( err );
	return false;
    }

    QElapsedTimer tm;
    tm.start();
    const int ninl = grid.ninl();
    const int ncrl = grid.ncrl();
    const int nz = grid.nz;
    const size_t total = grid.total();
    model.grid = grid;
    model.ln_ai.assign( total, 0.f );
    model.vpvs.assign( total, 1.73f );
    std::vector<unsigned char> got( total, 0 );
    int ntr = 0, nsamp = 0;

    {
	SeisTrcReader rdr( mid, Seis::Vol );
	rdr.forceFloatData();
	if ( !rdr.prepareWork() )
	{
	    report = QStringLiteral("趋势体模型：无法打开地震体读取器");
	    return false;
	}
	SeisTrc trc;
	while ( rdr.get(trc) )
	{
	    const BinID bid = trc.info().binID();
	    const int di = bid.inl() - grid.inl0;
	    const int dc = bid.crl() - grid.crl0;
	    if ( di<0 || dc<0 || di%grid.inlstep!=0 || dc%grid.crlstep!=0 )
		continue;
	    const int il = di/grid.inlstep;
	    const int ic = dc/grid.crlstep;
	    if ( il>=ninl || ic>=ncrl )
		continue;
	    const size_t base = (size_t)( il*ncrl + ic )*(size_t)nz;
	    const double st = trc.info().sampling_.start_;
	    const double sdt = trc.info().sampling_.step_;
	    if ( sdt<=0.0 )
		continue;
	    for ( int k=0; k<nz; k++ )
	    {
		const double t = (double)grid.t0 + (double)k*(double)grid.dt;
		const float v = sampleTrcAt( trc, t, st, sdt );
		if ( std::isfinite(v) && v>1.f && v<1e9f )
		{
		    model.ln_ai[base+k] = (float)std::log( (double)v );
		    got[base+k] = 1;
		    nsamp++;
		}
	    }
	    ntr++;
	}
    }
    if ( ntr<1 )
    {
	report = QStringLiteral("趋势体模型：地震体与网格范围不重叠");
	return false;
    }

    // 缺失采样（边界无效值/空道）按所在时间层有效均值填补
    std::vector<double> lsum( nz, 0.0 );
    std::vector<int> lcnt( nz, 0 );
    for ( int il=0; il<ninl; il++ )
    {
	for ( int ic=0; ic<ncrl; ic++ )
	{
	    const size_t base = (size_t)( il*ncrl + ic )*(size_t)nz;
	    for ( int k=0; k<nz; k++ )
	    {
		if ( got[base+k] )
		{
		    lsum[k] += (double)model.ln_ai[base+k];
		    lcnt[k]++;
		}
	    }
	}
    }
    double gsum = 0.0;
    int gcnt = 0;
    for ( int k=0; k<nz; k++ )
    {
	if ( lcnt[k]>0 )
	{
	    gsum += lsum[k];
	    gcnt += lcnt[k];
	}
    }
    if ( gcnt<1 )
    {
	report = QStringLiteral("趋势体模型：网格内没有正的阻抗有效值");
	return false;
    }
    const double gmean = gsum/(double)gcnt;
    size_t nfilled = 0;
    double aiSum = 0.0, aiMin = 1e300, aiMax = -1e300;
    for ( int il=0; il<ninl; il++ )
    {
	for ( int ic=0; ic<ncrl; ic++ )
	{
	    const size_t base = (size_t)( il*ncrl + ic )*(size_t)nz;
	    for ( int k=0; k<nz; k++ )
	    {
		if ( !got[base+k] )
		{
		    model.ln_ai[base+k] = (float)( lcnt[k]>0
			? lsum[k]/(double)lcnt[k] : gmean );
		    nfilled++;
		}
		const double aiv = std::exp( (double)model.ln_ai[base+k] );
		aiSum += aiv;
		aiMin = std::min( aiMin, aiv );
		aiMax = std::max( aiMax, aiv );
	    }
	}
    }
    model.ok = true;
    model.valid = got;

    QString rpt;
    rpt += QStringLiteral("趋势体低频模型（作为 BLI 先验趋势 ln(AI)）\n");
    rpt += QStringLiteral("  趋势体：%1  (%2)\n")
		.arg( cubekey )
		.arg( QString::fromLocal8Bit(ioobj->name().buf()) );
    rpt += QStringLiteral("  网格：inline %1..%2 step %3 (%4)，"
			  "xline %5..%6 step %7 (%8)，z %9 样点 dt=%10 ms\n")
		.arg( grid.inl0 ).arg( grid.inl1 ).arg( grid.inlstep ).arg( ninl )
		.arg( grid.crl0 ).arg( grid.crl1 ).arg( grid.crlstep ).arg( ncrl )
		.arg( nz ).arg( grid.dt*1000.f, 0, 'f', 2 );
    rpt += QStringLiteral("  读取道数：%1，有效采样：%2，趋势未覆盖（内部层均值填补、"
			  "输出置空）：%3\n")
		.arg( ntr ).arg( nsamp ).arg( (int)nfilled );
    rpt += QStringLiteral("  趋势 AI：min %1e6，max %2e6，mean %3e6\n")
		.arg( aiMin/1e6, 0, 'f', 3 ).arg( aiMax/1e6, 0, 'f', 3 )
		.arg( (aiSum/(double)total)/1e6, 0, 'f', 3 );
    rpt += QStringLiteral("  耗时：%1 s\n").arg( tm.elapsed()/1000.0, 0, 'f', 2 );
    report = rpt;
    return true;
}


bool GeoDevInv::loadWaveletFile( const QString& fn, float grid_dt,
				 std::vector<float>& wavelet, int& shift,
				 QString& report )
{
    wavelet.clear();
    shift = 0;
    QFile f( fn );
    if ( !f.open(QIODevice::ReadOnly) )
    {
	report = QStringLiteral("无法打开子波文件：%1").arg( fn );
	return false;
    }
    const QString txt = QString::fromLatin1( f.readAll() );
    f.close();
    const QStringList lines = txt.split( QLatin1Char('\n') );
    int L = -1;
    int hdrEnd = -1;
    double firstIdx = 0.0, srMs = 0.0;
    QString wname;
    for ( int i=0; i<lines.size(); i++ )
    {
	const QString ln = lines[i].trimmed();
	if ( ln.startsWith(QStringLiteral("Name:")) )
	    wname = ln.mid(5).trimmed();
	else if ( ln.startsWith(QStringLiteral("Length:")) )
	    L = ln.mid(7).trimmed().toInt();
	else if ( ln.startsWith(QStringLiteral("Index First Sample:")) )
	    firstIdx = ln.mid(19).trimmed().toDouble();
	else if ( ln.startsWith(QStringLiteral("Sample Rate:")) )
	    srMs = ln.mid(12).trimmed().toDouble();
	else if ( ln==QStringLiteral("!") && ( L>0 || srMs>0 ) )
	{
	    hdrEnd = i;
	    break;
	}
    }
    if ( hdrEnd<0 || L<1 )
    {
	report = QStringLiteral("子波文件格式无法识别（缺少 Length/分隔符）：%1").arg( fn );
	return false;
    }
    std::vector<double> vals;
    vals.reserve( (size_t)L );
    for ( int i=hdrEnd+1; i<lines.size() && (int)vals.size()<L; i++ )
    {
	const QString ln = lines[i].trimmed();
	if ( ln.isEmpty() )
	    continue;
	if ( ln==QStringLiteral("!") )
	    break;
	bool ok = false;
	const double v = ln.toDouble( &ok );
	if ( ok )
	    vals.push_back( v );
    }
    if ( vals.empty() )
    {
	report = QStringLiteral("子波文件中没有采样值：%1").arg( fn );
	return false;
    }
    if ( (int)vals.size()<L )
	L = (int)vals.size();
    if ( srMs<=0.0 )
	srMs = (double)grid_dt*1000.0;
    const double gdtMs = (double)grid_dt*1000.0;
    if ( std::fabs( srMs-gdtMs )<0.01 )
    {
	wavelet.resize( (size_t)L );
	for ( int i=0; i<L; i++ )
	    wavelet[(size_t)i] = (float)vals[(size_t)i];
	shift = (int)std::llround( firstIdx );
    }
    else
    {
	// 重采样到网格 dt，保持首样点时间不变
	const double tStartMs = firstIdx*srMs;
	const double tEndMs = (firstIdx+(double)(L-1))*srMs;
	const int newFirst = (int)std::llround( tStartMs/gdtMs );
	const int newLast = (int)std::llround( tEndMs/gdtMs );
	const int newL = std::max( 1, newLast-newFirst+1 );
	wavelet.assign( (size_t)newL, 0.f );
	for ( int k=0; k<newL; k++ )
	{
	    const double tMs = (double)(newFirst+k)*gdtMs;
	    const double pos = (tMs-tStartMs)/srMs;
	    if ( pos<-1e-6 || pos>(double)(L-1)+1e-6 )
		continue;
	    const int i0 = std::max( 0, std::min( L-1, (int)std::floor(pos+1e-9) ) );
	    const int i1 = std::min( L-1, i0+1 );
	    const double fr = clampD( pos-(double)i0, 0.0, 1.0 );
	    wavelet[(size_t)k] = (float)( vals[(size_t)i0]*(1.0-fr) +
					  vals[(size_t)i1]*fr );
	}
	shift = newFirst;
    }
    double pk = 0.0, e2 = 0.0;
    for ( float v : wavelet )
    {
	pk = std::max( pk, (double)std::fabs(v) );
	e2 += (double)v*(double)v;
    }
    report = QStringLiteral("已读取子波文件：%1（%2，%3 点，首样点 %4，采样率 %5 ms）"
			    " → 网格 %6 点，首样点 %7 样点，峰值 %8，RMS %9")
		.arg( fn ).arg( wname.isEmpty() ? QStringLiteral("未命名") : wname )
		.arg( L ).arg( firstIdx, 0, 'f', 0 ).arg( srMs, 0, 'f', 2 )
		.arg( (int)wavelet.size() ).arg( shift )
		.arg( pk, 0, 'f', 1 )
		.arg( std::sqrt( e2/std::max(1,(int)wavelet.size()) ), 0, 'f', 1 );
    return true;
}


bool GeoDevInv::runBayesianInversion( const QString& seikey, const Grid3D& grid,
		      const std::vector<float>& wavelet, int wavelet_shift,
		      const LowFreqModel& trend, const BLIParams& prm,
		      const WellProfile* tie,
		      InversionResult& res, QString& report,
		      const std::function<void(int,int)>& progress )
{
    res = InversionResult();
    res.grid = grid;
    if ( grid.ninl()<1 || grid.ncrl()<1 || grid.nz<2 )
    {
	report = QStringLiteral("BLI：网格无效");
	return false;
    }
    if ( wavelet.empty() )
    {
	report = QStringLiteral("BLI：缺少子波");
	return false;
    }
    if ( !trend.ok || trend.ln_ai.size()!=grid.total() )
    {
	report = QStringLiteral("BLI：趋势模型缺失或与网格尺寸不一致");
	return false;
    }
    if ( trend.grid.ninl()!=grid.ninl() || trend.grid.ncrl()!=grid.ncrl() ||
	 trend.grid.nz!=grid.nz || trend.grid.inl0!=grid.inl0 ||
	 trend.grid.crl0!=grid.crl0 )
    {
	report = QStringLiteral("BLI：趋势模型网格与反演网格不一致");
	return false;
    }
    MultiID mid;
    if ( !parseMid(seikey, mid) )
    {
	report = QStringLiteral("BLI：无效地震体标识");
	return false;
    }
    PtrMan<IOObj> ioobj = IOM().get( mid );
    if ( !ioobj )
    {
	report = QStringLiteral("BLI：工区数据库中找不到地震体");
	return false;
    }
    QString err;
    if ( !verifyTimeVolume(*ioobj, err) )
    {
	report = QStringLiteral("BLI：%1").arg( err );
	return false;
    }

    QElapsedTimer tm;
    tm.start();
    const int ninl = grid.ninl();
    const int ncrl = grid.ncrl();
    const int nz = grid.nz;
    const size_t total = grid.total();
    const double dt = (double)grid.dt;

    //---- 趋势统计与先验相对标准差 -------------------------------------
    double trendSum = 0.0;
    size_t trendCnt = 0;
    for ( float lv : trend.ln_ai )
    {
	if ( !std::isfinite(lv) )
	    continue;
	const double aiv = std::exp( (double)lv );
	if ( !std::isfinite(aiv) || aiv<=0.0 )
	    continue;
	trendSum += aiv;
	trendCnt++;
    }
    if ( trendCnt<1 || trendSum<=0.0 )
    {
	report = QStringLiteral("BLI：趋势模型没有有效数值");
	return false;
    }
    const double trendMean = trendSum/(double)trendCnt;
    const double sigmaM = std::max( (double)prm.ai_std, 1e-6 )/trendMean;

    //---- 子波卷积算子与线性化正演矩阵 G = W·D -------------------------
    WaveletOp op;
    op.init( nz, wavelet, wavelet_shift );
    if ( op.norm2<=0.f )
    {
	report = QStringLiteral("BLI：子波无效（能量为零）");
	return false;
    }
    std::vector<std::complex<float>> buf;
    std::vector<double> G( (size_t)nz*nz, 0.0 );
    std::vector<float> rvec( nz ), svec( nz );
    for ( int j=0; j<nz; j++ )
    {
	std::fill( rvec.begin(), rvec.end(), 0.f );
	// r_i = 0.5*(m_{i+1} - m_i), 行内 m = ln(AI) - ln(trend)
	if ( j-1>=0 )
	    rvec[j-1] += 0.5f;
	if ( j<=nz-2 )
	    rvec[j] -= 0.5f;
	op.apply( rvec.data(), svec.data(), false, buf );
	for ( int i=0; i<nz; i++ )
	    G[(size_t)i*nz + j] = (double)svec[i];
    }

    //---- 先验协方差核 K（高斯垂向相关） ------------------------------
    const double tau = (double)prm.corr_dist_ms/1000.0;
    std::vector<double> K( (size_t)nz*nz, 0.0 );
    for ( int i=0; i<nz; i++ )
    {
	for ( int j=0; j<nz; j++ )
	{
	    if ( tau>1e-9 )
	    {
		const double d = (double)(i-j)*dt/tau;
		K[(size_t)i*nz + j] = std::exp( -0.5*d*d );
	    }
	    else
		K[(size_t)i*nz + j] = ( i==j ? 1.0 : 0.0 );
	}
    }

    //---- 第一遍：统计地震 RMS / 标准差（用于噪声协方差） --------------
    double sumS = 0.0, sumS2 = 0.0;
    size_t nS = 0;
    {
	SeisTrcReader rdr1( mid, Seis::Vol );
	rdr1.forceFloatData();
	if ( !rdr1.prepareWork() )
	{
	    report = QStringLiteral("BLI：无法打开地震体读取器");
	    return false;
	}
	SeisTrc trc1;
	while ( rdr1.get(trc1) )
	{
	    const BinID bid = trc1.info().binID();
	    const int di = bid.inl() - grid.inl0;
	    const int dc = bid.crl() - grid.crl0;
	    if ( di<0 || dc<0 || di%grid.inlstep!=0 || dc%grid.crlstep!=0 )
		continue;
	    const int il = di/grid.inlstep;
	    const int ic = dc/grid.crlstep;
	    if ( il>=ninl || ic>=ncrl )
		continue;
	    const double st = trc1.info().sampling_.start_;
	    const double sdt = trc1.info().sampling_.step_;
	    if ( sdt<=0.0 )
		continue;
	    for ( int k=0; k<nz; k++ )
	    {
		const double t = (double)grid.t0 + (double)k*dt;
		const float v = sampleTrcAt( trc1, t, st, sdt );
		if ( std::isfinite(v) )
		{
		    sumS += (double)v;
		    sumS2 += (double)v*(double)v;
		    nS++;
		}
	    }
	}
    }
    if ( nS<1 )
    {
	report = QStringLiteral("BLI：地震体在网格内没有有效采样");
	return false;
    }
    const double sMean = sumS/(double)nS;
    double sVar = sumS2/(double)nS - sMean*sMean;
    if ( sVar<0.0 )
	sVar = 0.0;
    const double seisStd = std::sqrt( sVar );
    res.rms_seis = std::sqrt( sumS2/(double)nS );
    double sigmaD = (double)prm.noise_pct/100.0 * seisStd;
    const double sigmaFloor = 1e-6*std::max( 1.0, res.rms_seis );
    if ( sigmaD<sigmaFloor )
	sigmaD = sigmaFloor;
    res.noise_sigma = sigmaD;

    //---- H = σ_m² G K Gᵀ + σ_d² I，Cholesky 预计算滤波器 A ------------
    std::vector<double> GK( (size_t)nz*nz, 0.0 );
    for ( int i=0; i<nz; i++ )
    {
	const double* Gi = &G[(size_t)i*nz];
	for ( int k=0; k<nz; k++ )
	{
	    const double* Kk = &K[(size_t)k*nz];
	    double s = 0.0;
	    for ( int j=0; j<nz; j++ )
		s += Gi[j]*Kk[j];
	    GK[(size_t)i*nz + k] = s;
	}
    }
    std::vector<double> H( (size_t)nz*nz, 0.0 );
    for ( int i=0; i<nz; i++ )
    {
	for ( int l=0; l<=i; l++ )
	{
	    const double* GKi = &GK[(size_t)i*nz];
	    const double* Gl = &G[(size_t)l*nz];
	    double s = 0.0;
	    for ( int j=0; j<nz; j++ )
		s += GKi[j]*Gl[j];
	    s *= sigmaM*sigmaM;
	    if ( i==l )
		s += sigmaD*sigmaD;
	    H[(size_t)i*nz + l] = s;
	    H[(size_t)l*nz + i] = s;
	}
    }
    std::vector<double> L = H;
    if ( !choleskyFactor( nz, L ) )
    {
	report = QStringLiteral("BLI：后验协方差矩阵奇异（Cholesky 分解失败）");
	return false;
    }
    // solve H·B = σ_m²·G·K，A = Bᵀ；后验均值 m̂ = A·d
    std::vector<double> A( (size_t)nz*nz, 0.0 );
    std::vector<double> rhs( nz ), sol( nz );
    for ( int col=0; col<nz; col++ )
    {
	for ( int i=0; i<nz; i++ )
	    rhs[i] = sigmaM*sigmaM*GK[(size_t)i*nz + col];
	choleskySolve( nz, L, rhs.data(), sol.data() );
	for ( int i=0; i<nz; i++ )
	    A[(size_t)col*nz + i] = sol[i];
    }

    //---- 逐道反演 ------------------------------------------------------
    res.ai.assign( total, 0.f );
    res.vpvs.assign( total, 1.73f );
    res.residual.assign( total, 0.f );
    res.synthetic.assign( total, 0.f );
    res.rel_ai.assign( total, 0.f );
    std::vector<unsigned char> done( total, 0 );
    const bool hasMask = !trend.valid.empty() && trend.valid.size()==total;
    const float nanf = std::numeric_limits<float>::quiet_NaN();

    std::vector<float> d( nz ), syn( nz ), resTrace( nz );
    std::vector<float> mu( nz ), muUse, lnInv( nz ), mhat( nz ), lnFinal;
    std::vector<float> lp1, lp2;

    int nproc = 0;
    double gSyn2 = 0.0, gRes2 = 0.0, gSeis2 = 0.0, gPert2 = 0.0;
    long gN = 0, gCorrN = 0;
    double gCorrSum = 0.0;
    double aiSum = 0.0, aiMin = 1e300, aiMax = -1e300;

    SeisTrcReader rdr( mid, Seis::Vol );
    rdr.forceFloatData();
    if ( !rdr.prepareWork() )
    {
	report = QStringLiteral("BLI：无法打开地震体读取器");
	return false;
    }
    SeisTrc trc;
    while ( rdr.get(trc) )
    {
	const BinID bid = trc.info().binID();
	const int di = bid.inl() - grid.inl0;
	const int dc = bid.crl() - grid.crl0;
	if ( di<0 || dc<0 || di%grid.inlstep!=0 || dc%grid.crlstep!=0 )
	    continue;
	const int il = di/grid.inlstep;
	const int ic = dc/grid.crlstep;
	if ( il>=ninl || ic>=ncrl )
	    continue;
	const size_t base = (size_t)( il*ncrl + ic )*(size_t)nz;
	const double st = trc.info().sampling_.start_;
	const double sdt = trc.info().sampling_.step_;
	if ( sdt<=0.0 )
	    continue;

	for ( int k=0; k<nz; k++ )
	{
	    const double t = (double)grid.t0 + (double)k*dt;
	    float v = sampleTrcAt( trc, t, st, sdt );
	    if ( !std::isfinite(v) )
		v = 0.f;
	    d[k] = v;
	    float lv = trend.ln_ai[base+k];
	    if ( !std::isfinite(lv) )
		lv = (float)std::log( std::max( trendMean, 1.0 ) );
	    mu[k] = lv;
	}
	if ( prm.filter_trends )
	    lowPassTrace( mu.data(), nz, dt, (double)prm.cutoff_hz, muUse );
	else
	    muUse = mu;

	// m̂ = A·d
	for ( int i=0; i<nz; i++ )
	{
	    const double* Ai = &A[(size_t)i*nz];
	    double acc = 0.0;
	    for ( int j=0; j<nz; j++ )
		acc += Ai[j]*(double)d[j];
	    mhat[i] = (float)clampD( acc, -0.8, 0.8 );
	    lnInv[i] = muUse[i] + mhat[i];
	}
	// 合成地震与残差
	for ( int i=0; i<nz; i++ )
	{
	    const double* Gi = &G[(size_t)i*nz];
	    double acc = 0.0;
	    for ( int j=0; j<nz; j++ )
		acc += Gi[j]*(double)mhat[j];
	    syn[i] = (float)acc;
	    resTrace[i] = d[i] - syn[i];
	}
	// 低频来源选择
	if ( prm.preserve_low_freq )
	{
	    lowPassTrace( lnInv.data(), nz, dt, (double)prm.cutoff_hz, lp1 );
	    lowPassTrace( mu.data(), nz, dt, (double)prm.cutoff_hz, lp2 );
	    lnFinal.resize( nz );
	    for ( int k=0; k<nz; k++ )
		lnFinal[k] = lp2[k] + ( lnInv[k] - lp1[k] );
	}
	else
	    lnFinal = lnInv;

	// P5: optional output low-pass to suppress high-frequency overshoot.
	// Diagnostics showed BLI injects excessive >10Hz AI energy that does not
	// match well logs; low-passing the log-impedance to ~8Hz raises well
	// agreement substantially. 0 => no filtering (legacy behaviour).
	std::vector<float> lpOut;
	if ( prm.output_lp_hz>0.f )
	{
	    // Smooth ONLY the perturbation lnFinal-mu, then add mu back, so the
	    // low-frequency trend stays untouched (no systematic DC shift).
	    // Use boundary-clamped Gaussian smoothing (equivalent to a low-pass)
	    // rather than the FFT lowPassTrace: the latter zero-pads to nextPow2(2n)
	    // and wrap-around corrupts the ends of a full-length 1001-sample trace.
	    const float sm_ms = 1000.f/( 6.2831853f*prm.output_lp_hz );
	    std::vector<float> pert( nz );
	    for ( int k=0; k<nz; k++ )
		pert[k] = lnFinal[k] - mu[k];
	    smoothGauss( pert, (float)dt, sm_ms, lpOut );
	    for ( int k=0; k<nz; k++ )
		lnFinal[k] = mu[k] + lpOut[k];
	}

	// 输出道与统计（trend 有效掩膜外输出置空 NaN）
	for ( int k=0; k<nz; k++ )
	{
	    if ( hasMask && !trend.valid[base+k] )
	    {
		res.ai[base+k] = nanf;
		res.synthetic[base+k] = nanf;
		res.residual[base+k] = nanf;
		res.rel_ai[base+k] = nanf;
		res.vpvs[base+k] = 1.73f;
		done[base+k] = 2;
		continue;
	    }
	    const double muOrig = (double)mu[k];
	    const double trendAI = std::exp( muOrig );
	    const double rel = std::exp( clampD( (double)lnFinal[k] - muOrig,
						 -5.0, 5.0 ) ) - 1.0;
	    double aiv = trendAI*(1.0 + rel);
	    if ( !std::isfinite(aiv) || aiv<=0.0 )
		aiv = trendAI;
	    const float af = (float)aiv;
	    res.ai[base+k] = af;
	    res.synthetic[base+k] = syn[k];
	    res.residual[base+k] = resTrace[k];
	    res.rel_ai[base+k] = (float)rel;
	    const float rr = std::isfinite(trend.vpvs[base+k]) &&
			     trend.vpvs[base+k]>0.0f
			     ? trend.vpvs[base+k] : 1.73f;
	    res.vpvs[base+k] = rr;
	    done[base+k] = 1;

	    aiSum += aiv;
	    aiMin = std::min( aiMin, aiv );
	    aiMax = std::max( aiMax, aiv );
	    const double pert = aiv - trendAI;
	    gPert2 += pert*pert;
	    gSeis2 += (double)d[k]*(double)d[k];
	    gSyn2 += (double)syn[k]*(double)syn[k];
	    gRes2 += (double)resTrace[k]*(double)resTrace[k];
	    gN++;
	}
	// 逐道合成-地震相关系数（仅统计有效样点，按均值校正）
	{
	    double td = 0.0, ts = 0.0;
	    int ncnt = 0;
	    for ( int k=0; k<nz; k++ )
	    {
		if ( done[base+k]!=1 )
		    continue;
		td += (double)d[k];
		ts += (double)syn[k];
		ncnt++;
	    }
	    if ( ncnt>=8 )
	    {
		const double md = td/(double)ncnt, ms = ts/(double)ncnt;
		double vd = 0.0, vs = 0.0, cv = 0.0;
		for ( int k=0; k<nz; k++ )
		{
		    if ( done[base+k]!=1 )
			continue;
		    const double dd = (double)d[k]-md;
		    const double ss = (double)syn[k]-ms;
		    vd += dd*dd;
		    vs += ss*ss;
		    cv += dd*ss;
		}
		if ( vd>1e-18 && vs>1e-18 )
		{
		    gCorrSum += cv/std::sqrt( vd*vs );
		    gCorrN++;
		}
	    }
	}
	nproc++;
	if ( progress && (nproc%8)==0 )
	    progress( nproc, (int)(ninl*ncrl) );
    }

    if ( nproc<1 || gN<1 )
    {
	report = QStringLiteral("BLI：读取到 0 道（地震体与网格范围不重叠）");
	return false;
    }

    // 缺失道用趋势补齐
    int nmissing = 0;
    for ( int il=0; il<ninl; il++ )
    {
	for ( int ic=0; ic<ncrl; ic++ )
	{
	    const size_t base = (size_t)( il*ncrl + ic )*(size_t)nz;
	    if ( done[base] )
		continue;
	    nmissing++;
	    for ( int k=0; k<nz; k++ )
	    {
		if ( hasMask && !trend.valid[base+k] )
		{
		    res.ai[base+k] = nanf;
		    res.synthetic[base+k] = nanf;
		    res.residual[base+k] = nanf;
		    res.rel_ai[base+k] = nanf;
		    res.vpvs[base+k] = 1.73f;
		    continue;
		}
		const double lv = std::isfinite(trend.ln_ai[base+k])
				? (double)trend.ln_ai[base+k] : 0.0;
		res.ai[base+k] = (float)std::exp( lv );
		res.synthetic[base+k] = 0.f;
		res.residual[base+k] = 0.f;
		res.rel_ai[base+k] = 0.f;
		res.vpvs[base+k] = std::isfinite(trend.vpvs[base+k]) &&
				   trend.vpvs[base+k]>0.f
				   ? trend.vpvs[base+k] : 1.73f;
	    }
	}
    }

    res.is_bli = true;
    res.ok = true;
    res.ai_min = (float)aiMin;
    res.ai_max = (float)aiMax;
    res.ai_mean = (float)( aiSum/(double)gN );
    res.ratio_min = 1.73f;
    res.ratio_max = 1.73f;
    res.rms_resid = std::sqrt( gRes2/(double)gN );
    res.rms_syn = std::sqrt( gSyn2/(double)gN );
    res.trace_corr_mean = gCorrN>0 ? gCorrSum/(double)gCorrN : 0.0;
    res.pert_rms = std::sqrt( gPert2/(double)gN );
    res.pert_pct = 100.0*res.pert_rms/trendMean;
    res.elapsed_s = tm.elapsed()/1000.0;
    res.alg = QStringLiteral(
	"贝叶斯线性反演 BLI（LTrace Acoustic 风格：高斯垂向先验 + 噪声协方差）" );

    //---- 井点质控 ------------------------------------------------------
    double wellCorr = 0.0, wellRmse = 0.0;
    int wellN = 0;
    QString qcStr = QStringLiteral("  （未提供标定井，跳过）");
    if ( tie && tie->ok && !tie->ai.empty() && tie->dt>0.f )
    {
	int bil = (int)std::llround(
	    (double)(tie->inl - grid.inl0)/(double)grid.inlstep );
	int bic = (int)std::llround(
	    (double)(tie->crl - grid.crl0)/(double)grid.crlstep );
	bil = std::max( 0, std::min( ninl-1, bil ) );
	bic = std::max( 0, std::min( ncrl-1, bic ) );
	const size_t base = (size_t)( bil*ncrl + bic )*(size_t)nz;
	if ( done[base] )
	{
	    const int tnz = (int)tie->ai.size();
	    const double tTie0 = tie->time.empty() ? 0.0 : (double)tie->time[0];
	    const double tTieDt = (double)tie->dt;
	    std::vector<double> xv, yv;
	    xv.reserve( (size_t)nz );
	    yv.reserve( (size_t)nz );
	    for ( int k=0; k<nz; k++ )
	    {
		if ( hasMask && !trend.valid[base+k] )
		    continue;
		const double t = (double)grid.t0 + (double)k*dt;
		const double pos = (t - tTie0)/tTieDt;
		if ( pos<0.0 || pos>(double)(tnz-1) )
		    continue;
		const int i0 = std::min( tnz-1, (int)std::floor(pos) );
		const int i1 = std::min( tnz-1, i0+1 );
		const double fr = pos-(double)i0;
		const double wv = (double)tie->ai[i0]*(1.0-fr) +
				  (double)tie->ai[i1]*fr;
		if ( wv<=0.0 )
		    continue;
		xv.push_back( (double)res.ai[base+k] );
		yv.push_back( wv );
	    }
	    const int n = (int)xv.size();
	    if ( n>=8 )
	    {
		double sx=0, sy=0, sxx=0, syy=0, sxy=0;
		for ( int i=0; i<n; i++ )
		{
		    sx += xv[i]; sy += yv[i];
		    sxx += xv[i]*xv[i]; syy += yv[i]*yv[i];
		    sxy += xv[i]*yv[i];
		}
		const double vx = sxx - sx*sx/(double)n;
		const double vy = syy - sy*sy/(double)n;
		if ( vx>0.0 && vy>0.0 )
		    wellCorr = (sxy - sx*sy/(double)n)/std::sqrt( vx*vy );
		double mse = 0.0;
		for ( int i=0; i<n; i++ )
		{
		    const double rel = (xv[i]-yv[i])/yv[i];
		    mse += rel*rel;
		}
		wellRmse = std::sqrt( mse/(double)n )*100.0;
		wellN = n;
		qcStr = QStringLiteral("  井点质控：井位 (%1,%2) 网格道与测井 AI 相关系数 %3，"
				       "相对 RMSE %4%，%5 样点")
			.arg( tie->inl ).arg( tie->crl )
			.arg( wellCorr, 0, 'f', 4 )
			.arg( wellRmse, 0, 'f', 2 ).arg( n );
	    }
	}
    }
    res.well_corr = wellCorr;
    res.well_rmse = wellRmse;
    res.well_n = wellN;

    const double synPct = 100.0*res.rms_syn/std::max(1e-9,res.rms_seis);
    const double resPct = 100.0*res.rms_resid/std::max(1e-9,res.rms_seis);
    QString rpt;
    rpt += QStringLiteral("贝叶斯线性反演结果（BLI · 复刻 LTrace Acoustic）\n");
    rpt += QStringLiteral("  算法：%1\n").arg( res.alg );
    rpt += QStringLiteral("  模型：d = W·D(m) + e；m = ln(AI) − ln(趋势) ~ N(0, σ_m²K)；"
			  "D = 0.5·Δ，K = 高斯垂向相关核\n");
    rpt += QStringLiteral("  参数：AI 标准差 %1（趋势均值 %2e6 → σ_m = %3 相对），"
			  "垂向相关距离 %4 ms，噪声水平 %5%"
			  "（地震 std %6 → σ_d %7）\n")
		.arg( (double)prm.ai_std, 0, 'f', 1 )
		.arg( trendMean/1e6, 0, 'f', 3 )
		.arg( sigmaM, 0, 'f', 5 )
		.arg( (double)prm.corr_dist_ms, 0, 'f', 2 )
		.arg( (double)prm.noise_pct, 0, 'f', 2 )
		.arg( seisStd, 0, 'f', 1 )
		.arg( sigmaD, 0, 'f', 1 );
    rpt += QStringLiteral("  趋势低通滤波：%1（截止 %2 Hz）；保留输入低频：%3\n")
		.arg( prm.filter_trends ? QStringLiteral("是") : QStringLiteral("否") )
		.arg( (double)prm.cutoff_hz, 0, 'f', 2 )
		.arg( prm.preserve_low_freq ? QStringLiteral("是")
					    : QStringLiteral("否") );
    rpt += QStringLiteral("  网格：inline %1..%2 step %3 (%4)，"
			  "xline %5..%6 step %7 (%8)，z %9 样点 dt=%10 ms，共 %11 道\n")
		.arg( grid.inl0 ).arg( grid.inl1 ).arg( grid.inlstep ).arg( ninl )
		.arg( grid.crl0 ).arg( grid.crl1 ).arg( grid.crlstep ).arg( ncrl )
		.arg( nz ).arg( grid.dt*1000.f, 0, 'f', 2 )
		.arg( ninl*ncrl );
    rpt += QStringLiteral("  处理道数：%1（缺失道用趋势补 %2）；子波：%3 点，时移 %4 样点\n")
		.arg( nproc ).arg( nmissing )
		.arg( (int)wavelet.size() ).arg( wavelet_shift );
    if ( hasMask )
	rpt += QStringLiteral("  趋势有效掩膜：有效样点 %1 / %2（趋势未覆盖区输出置空）\n")
		.arg( (qlonglong)gN ).arg( (qulonglong)total );
    rpt += QStringLiteral("  地震 RMS：%1；合成地震 RMS：%2（%3% 地震）；"
			  "残差 RMS：%4（%5% 地震）；逐道 合成-地震 相关均值：%6\n")
		.arg( res.rms_seis, 0, 'f', 1 )
		.arg( res.rms_syn, 0, 'f', 1 ).arg( synPct, 0, 'f', 2 )
		.arg( res.rms_resid, 0, 'f', 1 ).arg( resPct, 0, 'f', 2 )
		.arg( res.trace_corr_mean, 0, 'f', 3 );
    rpt += QStringLiteral("  P 波阻抗 AI：min %1e6，max %2e6，mean %3e6；"
			  "AI 扰动 RMS %4（%5% 趋势均值）\n")
		.arg( aiMin/1e6, 0, 'f', 3 )
		.arg( aiMax/1e6, 0, 'f', 3 )
		.arg( res.ai_mean/1e6, 0, 'f', 3 )
		.arg( res.pert_rms, 0, 'f', 1 )
		.arg( res.pert_pct, 0, 'f', 2 );
    rpt += qcStr + QStringLiteral("\n");
    rpt += QStringLiteral("  耗时：%1 s\n").arg( res.elapsed_s, 0, 'f', 2 );
    report = rpt;
    return true;
}


/*==================== 地质统计学反演（StatMod 风格）辅助 ====================*/

namespace
{

struct GsRng
{
    unsigned long long s = 88172645463325252ull;
    explicit GsRng( unsigned long long seed )
    {
	s = seed ? seed : 88172645463325252ull;
	for ( int i=0; i<4; i++ ) nextU64();
    }
    unsigned long long nextU64()
    {
	s ^= s << 13;
	s ^= s >> 7;
	s ^= s << 17;
	return s;
    }
    double uniform()
    {
	return (double)( nextU64() >> 11 )*( 1.0/9007199254740992.0 );
    }
    double normal()
    {
	const double u1 = std::max( 1e-12, uniform() );
	const double u2 = uniform();
	return std::sqrt( -2.0*std::log( u1 ) )*std::cos( 2.0*PI*u2 );
    }
};

static double gsCorr1D( int lag, double range, double expFrac )
{
    const double h = std::fabs( (double)lag );
    if ( h<=0.0 ) return 1.0;
    if ( range<=1e-9 ) return 0.0;
    const double f = clampD( expFrac, 0.0, 1.0 );
    return (1.0-f)*std::exp( -0.5*(h/range)*(h/range) )
	   + f*std::exp( -h/range );
}

// 一维协方差核的谱平方根（零填充循环嵌入，长度 M >= 2n-1）
static bool gsKernelSqrt( int n, double range, double expFrac,
			  int& M, std::vector<float>& hspec )
{
    M = nextPow2( std::max( 4, 2*n-1 ) );
    std::vector<std::complex<float>> k( (size_t)M,
					std::complex<float>(0.f,0.f) );
    for ( int lag=0; lag<M; lag++ )
    {
	const int d = lag <= M/2 ? lag : M-lag;
	double c = 0.0;
	if ( d==0 ) c = 1.0;
	else if ( d<n ) c = gsCorr1D( d, range, expFrac );
	k[(size_t)lag] = std::complex<float>( (float)c, 0.f );
    }
    fftRadix2( k, false );
    hspec.assign( (size_t)M, 0.f );
    double smax = 0.0;
    for ( int i=0; i<M; i++ )
    {
	const double s = std::max( 0.0, (double)k[(size_t)i].real() );
	hspec[(size_t)i] = (float)s;
	smax = std::max( smax, s );
    }
    if ( smax<=0.0 )
	return false;
    for ( int i=0; i<M; i++ )
	hspec[(size_t)i] = (float)std::sqrt(
	    std::max( 0.0, (double)hspec[(size_t)i] ) );
    return true;
}

static void gsFilterAxis( std::vector<float>& field, int ninl, int ncrl, int nz,
			  int axis, const std::vector<float>& hspec, int M )
{
    std::vector<std::complex<float>> buf( (size_t)M );
    auto doLine = [&]()
    {
	fftRadix2( buf, false );
	for ( int i=0; i<M; i++ )
	    buf[(size_t)i] *= hspec[(size_t)i];
	fftRadix2( buf, true );
    };
    if ( axis==0 )	// 垂向 z
    {
	for ( int il=0; il<ninl; il++ )
	    for ( int ic=0; ic<ncrl; ic++ )
	    {
		const size_t base = (size_t)( il*ncrl + ic )*(size_t)nz;
		std::fill( buf.begin(), buf.end(),
			   std::complex<float>(0.f,0.f) );
		for ( int k=0; k<nz; k++ )
		    buf[(size_t)k] = std::complex<float>( field[base+k], 0.f );
		doLine();
		for ( int k=0; k<nz; k++ )
		    field[base+k] = buf[(size_t)k].real();
	    }
    }
    else if ( axis==1 )	// xline
    {
	for ( int il=0; il<ninl; il++ )
	    for ( int k=0; k<nz; k++ )
	    {
		std::fill( buf.begin(), buf.end(),
			   std::complex<float>(0.f,0.f) );
		for ( int ic=0; ic<ncrl; ic++ )
		    buf[(size_t)ic] = std::complex<float>(
			field[(size_t)( il*ncrl + ic )*(size_t)nz + k], 0.f );
		doLine();
		for ( int ic=0; ic<ncrl; ic++ )
		    field[(size_t)( il*ncrl + ic )*(size_t)nz + k] =
			buf[(size_t)ic].real();
	    }
    }
    else		// inline
    {
	for ( int ic=0; ic<ncrl; ic++ )
	    for ( int k=0; k<nz; k++ )
	    {
		std::fill( buf.begin(), buf.end(),
			   std::complex<float>(0.f,0.f) );
		for ( int il=0; il<ninl; il++ )
		    buf[(size_t)il] = std::complex<float>(
			field[(size_t)( il*ncrl + ic )*(size_t)nz + k], 0.f );
		doLine();
		for ( int il=0; il<ninl; il++ )
		    field[(size_t)( il*ncrl + ic )*(size_t)nz + k] =
			buf[(size_t)il].real();
	    }
    }
}

// 生成 3D 可分离 Gaussian+Exponential+Nugget 单位方差高斯随机场
static void gsGenerateField( std::vector<float>& field, int ninl, int ncrl,
			     int nz, double dt,
			     const GeoDevInv::GeoStatVariogram& v,
			     GsRng& rng )
{
    const size_t total = (size_t)ninl*(size_t)ncrl*(size_t)nz;
    field.resize( total );
    for ( size_t i=0; i<total; i++ )
	field[i] = (float)rng.normal();
    const double rz = std::max( 0.05, (double)v.range_v_ms/1000.0/dt );
    const double ril = std::max( 0.05, (double)v.range_inl_tr );
    const double rcrl = std::max( 0.05, (double)v.range_crl_tr );
    int M = 0;
    std::vector<float> hs;
    if ( gsKernelSqrt( nz, rz, v.exp_frac, M, hs ) )
	gsFilterAxis( field, ninl, ncrl, nz, 0, hs, M );
    if ( gsKernelSqrt( ncrl, rcrl, v.exp_frac, M, hs ) )
	gsFilterAxis( field, ninl, ncrl, nz, 1, hs, M );
    if ( gsKernelSqrt( ninl, ril, v.exp_frac, M, hs ) )
	gsFilterAxis( field, ninl, ncrl, nz, 2, hs, M );
    const double nug = clampD( v.nugget_frac, 0.0, 0.95 );
    if ( nug>0.0 )
    {
	const double a = std::sqrt( std::max( 0.0, 1.0-nug ) );
	const double b = std::sqrt( nug );
	for ( size_t i=0; i<total; i++ )
	    field[i] = (float)( a*(double)field[i] + b*rng.normal() );
    }
    double sumsq = 0.0;
    for ( float x : field )
	sumsq += (double)x*(double)x;
    const double sd = std::sqrt( sumsq/(double)std::max<size_t>(1,total) );
    if ( sd>1e-9 )
    {
	const double sc = 1.0/sd;
	for ( float& x : field )
	    x = (float)( (double)x*sc );
    }
}

// 构建与 BLI 相同的高斯先验下线性算子：G、后验增益 A、更新矩阵 B = I - A G
static bool gsBuildOperators( int nz, double dt,
			      const std::vector<float>& wavelet, int wshift,
			      double sigmaM, double sigmaD,
			      const GeoDevInv::GeoStatVariogram& var,
			      std::vector<double>& G, std::vector<double>& A,
			      std::vector<double>& B )
{
    if ( nz<2 || wavelet.empty() )
	return false;
    WaveletOp op;
    op.init( nz, wavelet, wshift );
    if ( op.norm2<=0.f )
	return false;
    G.assign( (size_t)nz*nz, 0.0 );
    std::vector<std::complex<float>> buf;
    std::vector<float> rvec( nz ), svec( nz );
    for ( int j=0; j<nz; j++ )
    {
	std::fill( rvec.begin(), rvec.end(), 0.f );
	if ( j-1>=0 )	rvec[j-1] += 0.5f;
	if ( j<=nz-2 )	rvec[j] -= 0.5f;
	op.apply( rvec.data(), svec.data(), false, buf );
	for ( int i=0; i<nz; i++ )
	    G[(size_t)i*nz + j] = (double)svec[i];
    }

    const double rz = std::max( 0.05, (double)var.range_v_ms/1000.0/dt );
    const double f = clampD( var.exp_frac, 0.0, 1.0 );
    const double nug = clampD( var.nugget_frac, 0.0, 0.95 );
    std::vector<double> K( (size_t)nz*nz, 0.0 );
    for ( int i=0; i<nz; i++ )
	for ( int j=0; j<nz; j++ )
	{
	    const double c = gsCorr1D( std::abs(i-j), rz, f );
	    K[(size_t)i*nz + j] = (1.0-nug)*c + ( i==j ? nug : 0.0 );
	}

    std::vector<double> GK( (size_t)nz*nz, 0.0 );
    for ( int i=0; i<nz; i++ )
    {
	const double* Gi = &G[(size_t)i*nz];
	for ( int k=0; k<nz; k++ )
	{
	    const double* Kk = &K[(size_t)k*nz];
	    double s = 0.0;
	    for ( int j=0; j<nz; j++ )
		s += Gi[j]*Kk[j];
	    GK[(size_t)i*nz + k] = s;
	}
    }
    std::vector<double> H( (size_t)nz*nz, 0.0 );
    for ( int i=0; i<nz; i++ )
	for ( int l=0; l<=i; l++ )
	{
	    const double* GKi = &GK[(size_t)i*nz];
	    const double* Gl = &G[(size_t)l*nz];
	    double s = 0.0;
	    for ( int j=0; j<nz; j++ )
		s += GKi[j]*Gl[j];
	    s *= sigmaM*sigmaM;
	    if ( i==l ) s += sigmaD*sigmaD;
	    H[(size_t)i*nz + l] = s;
	    H[(size_t)l*nz + i] = s;
	}
    std::vector<double> L = H;
    if ( !choleskyFactor( nz, L ) )
	return false;

    A.assign( (size_t)nz*nz, 0.0 );
    std::vector<double> rhs( nz ), sol( nz );
    for ( int col=0; col<nz; col++ )
    {
	for ( int i=0; i<nz; i++ )
	    rhs[i] = sigmaM*sigmaM*GK[(size_t)i*nz + col];
	choleskySolve( nz, L, rhs.data(), sol.data() );
	for ( int i=0; i<nz; i++ )
	    A[(size_t)col*nz + i] = sol[i];
    }
    B.assign( (size_t)nz*nz, 0.0 );
    for ( int i=0; i<nz; i++ )
	for ( int j=0; j<nz; j++ )
	{
	    double s = ( i==j ? 1.0 : 0.0 );
	    for ( int k=0; k<nz; k++ )
		s -= A[(size_t)i*nz + k]*G[(size_t)k*nz + j];
	    B[(size_t)i*nz + j] = s;
	}
    return true;
}

struct GsWellCol
{
    int		il = 0, ic = 0;
    int		obsStart = 0, obsCount = 0;
};

} // anonymous namespace


bool GeoDevInv::runGeoStatInversion( const QString& seikey, const Grid3D& grid,
		      const std::vector<float>& wavelet, int wavelet_shift,
		      const LowFreqModel& trend, const GeoStatParams& prm,
		      const WellProfile* tie,
		      GeoStatResult& res, QString& report,
		      const std::function<void(int,int)>& progress )
{
    res = GeoStatResult();
    res.grid = grid;
    if ( grid.ninl()<1 || grid.ncrl()<1 || grid.nz<2 )
    {
	report = QStringLiteral("GeoStat：网格无效");
	return false;
    }
    if ( wavelet.empty() )
    {
	report = QStringLiteral("GeoStat：缺少子波");
	return false;
    }
    if ( !trend.ok || trend.ln_ai.size()!=grid.total() )
    {
	report = QStringLiteral("GeoStat：趋势模型缺失或与网格尺寸不一致");
	return false;
    }
    if ( trend.grid.ninl()!=grid.ninl() || trend.grid.ncrl()!=grid.ncrl() ||
	 trend.grid.nz!=grid.nz || trend.grid.inl0!=grid.inl0 ||
	 trend.grid.crl0!=grid.crl0 )
    {
	report = QStringLiteral("GeoStat：趋势模型网格与反演网格不一致");
	return false;
    }
    MultiID mid;
    if ( !parseMid( seikey, mid ) )
    {
	report = QStringLiteral("GeoStat：无效地震体标识");
	return false;
    }
    PtrMan<IOObj> ioobj = IOM().get( mid );
    if ( !ioobj )
    {
	report = QStringLiteral("GeoStat：工区数据库中找不到地震体");
	return false;
    }
    QString err;
    if ( !verifyTimeVolume( *ioobj, err ) )
    {
	report = QStringLiteral("GeoStat：%1").arg( err );
	return false;
    }

    QElapsedTimer tm;
    tm.start();
    const int ninl = grid.ninl();
    const int ncrl = grid.ncrl();
    const int nz = grid.nz;
    const int ntr = ninl*ncrl;
    const size_t total = grid.total();
    const double dt = (double)grid.dt;
    const float nanf = std::numeric_limits<float>::quiet_NaN();
    int nreal = std::max( 1, std::min( 32, prm.n_realizations ) );

    //---- 趋势均值与先验标准差 -----------------------------------------
    double trendSum = 0.0;
    size_t trendCnt = 0;
    for ( float lv : trend.ln_ai )
    {
	if ( !std::isfinite(lv) )
	    continue;
	const double aiv = std::exp( (double)lv );
	if ( !std::isfinite(aiv) || aiv<=0.0 )
	    continue;
	trendSum += aiv;
	trendCnt++;
    }
    if ( trendCnt<1 || trendSum<=0.0 )
    {
	report = QStringLiteral("GeoStat：趋势模型没有有效数值");
	return false;
    }
    const double trendMean = trendSum/(double)trendCnt;
    const double sigmaM = std::max( (double)prm.ai_std, 1e-6 )/trendMean;

    //---- 读取地震到数组并统计（与 BLI 同口径） ------------------------
    std::vector<float> d( total, 0.f );
    std::vector<unsigned char> traceOk( (size_t)ntr, 0 );
    double sumS = 0.0, sumS2 = 0.0;
    size_t nS = 0;
    {
	SeisTrcReader rdr( mid, Seis::Vol );
	rdr.forceFloatData();
	if ( !rdr.prepareWork() )
	{
	    report = QStringLiteral("GeoStat：无法打开地震体读取器");
	    return false;
	}
	SeisTrc trc;
	while ( rdr.get(trc) )
	{
	    const BinID bid = trc.info().binID();
	    const int di = bid.inl() - grid.inl0;
	    const int dc = bid.crl() - grid.crl0;
	    if ( di<0 || dc<0 || di%grid.inlstep!=0 || dc%grid.crlstep!=0 )
		continue;
	    const int il = di/grid.inlstep;
	    const int ic = dc/grid.crlstep;
	    if ( il>=ninl || ic>=ncrl )
		continue;
	    const double st = trc.info().sampling_.start_;
	    const double sdt = trc.info().sampling_.step_;
	    if ( sdt<=0.0 )
		continue;
	    const size_t base = (size_t)( il*ncrl + ic )*(size_t)nz;
	    traceOk[(size_t)( il*ncrl + ic )] = 1;
	    for ( int k=0; k<nz; k++ )
	    {
		const double t = (double)grid.t0 + (double)k*dt;
		const float v = sampleTrcAt( trc, t, st, sdt );
		if ( std::isfinite(v) )
		{
		    d[base+k] = v;
		    sumS += (double)v;
		    sumS2 += (double)v*(double)v;
		    nS++;
		}
		else
		    d[base+k] = 0.f;
	    }
	}
    }
    if ( nS<1 )
    {
	report = QStringLiteral("GeoStat：地震体在网格内没有有效采样");
	return false;
    }
    const double sMean = sumS/(double)nS;
    double sVar = sumS2/(double)nS - sMean*sMean;
    if ( sVar<0.0 ) sVar = 0.0;
    const double seisStd = std::sqrt( sVar );
    const double rmsSeis = std::sqrt( sumS2/(double)nS );
    double sigmaD = (double)prm.noise_pct/100.0*seisStd;
    const double sigmaFloor = 1e-6*std::max( 1.0, rmsSeis );
    if ( sigmaD<sigmaFloor ) sigmaD = sigmaFloor;

    //---- 分层框架与有效掩膜（目的层窗 + TopPad/BasePad 镶边层） --------
    struct GsLayerSpan
    {
	int	kt0 = 0, kt1 = 0;	// 目的层样点范围
	int	kp0 = 0, kp1 = 0;	// 含镶边层的模拟样点范围
	float	cutoff = 0.f;		// 该层砂体 AI 阈值（观测统计后确定）
    };
    std::vector<GeoStatLayer> layers;
    if ( prm.layers.empty() )
    {
	GeoStatLayer l;
	l.top_ms = prm.target_top_ms;
	l.base_ms = prm.target_base_ms;
	l.pad_top_ms = prm.pad_top_ms;
	l.pad_base_ms = prm.pad_base_ms;
	l.sand_ai_cutoff = prm.sand_ai_cutoff;
	layers.push_back( l );
    }
    else
    {
	for ( const GeoStatLayer& l : prm.layers )
	    layers.push_back( l );
	if ( layers.size()>8 )
	    layers.resize( 8 );
    }
    auto msToK = [&]( double ms, int kdef )
    {
	if ( ms<=0.0 ) return kdef;
	const int k = (int)std::llround( ( ms/1000.0 - (double)grid.t0 )/dt );
	return std::max( 0, std::min( nz-1, k ) );
    };
    std::vector<GsLayerSpan> spans( layers.size() );
    for ( size_t li=0; li<layers.size(); li++ )
    {
	const GeoStatLayer& l = layers[li];
	GsLayerSpan& s = spans[li];
	s.kt0 = msToK( (double)l.top_ms, 0 );
	s.kt1 = msToK( (double)l.base_ms, nz-1 );
	if ( s.kt0>s.kt1 ) std::swap( s.kt0, s.kt1 );
	const int p0 = std::max( 0,
	    (int)std::llround( (double)l.pad_top_ms/1000.0/dt ) );
	const int p1 = std::max( 0,
	    (int)std::llround( (double)l.pad_base_ms/1000.0/dt ) );
	s.kp0 = std::max( 0, s.kt0 - p0 );
	s.kp1 = std::min( nz-1, s.kt1 + p1 );
	s.cutoff = l.sand_ai_cutoff;
    }
    const bool hasMask = !trend.valid.empty() && trend.valid.size()==total;
    auto sampleUsable = [&]( int il, int ic, int k ) -> bool
    {
	if ( !traceOk[(size_t)( il*ncrl + ic )] )
	    return false;
	const size_t idx = (size_t)( il*ncrl + ic )*(size_t)nz + (size_t)k;
	if ( hasMask && !trend.valid[idx] )
	    return false;
	return std::isfinite( trend.ln_ai[idx] );
    };
    // layerTarget：属于目的层；layerSim：属于目的层或镶边层；-1=无层
    std::vector<signed char> layerTarget( total, -1 );
    std::vector<signed char> layerSim( total, -1 );
    for ( size_t li=0; li<spans.size(); li++ )
    {
	const GsLayerSpan& s = spans[li];
	for ( int il=0; il<ninl; il++ )
	    for ( int ic=0; ic<ncrl; ic++ )
	    {
		if ( !traceOk[(size_t)( il*ncrl + ic )] )
		    continue;
		const size_t base = (size_t)( il*ncrl + ic )*(size_t)nz;
		for ( int k=s.kp0; k<=s.kp1; k++ )
		{
		    if ( !sampleUsable( il, ic, k ) )
			continue;
		    if ( layerSim[base+k]<0 )
			layerSim[base+k] = (signed char)li;
		}
		for ( int k=s.kt0; k<=s.kt1; k++ )
		{
		    if ( !sampleUsable( il, ic, k ) )
			continue;
		    if ( layerTarget[base+k]<0 )
			layerTarget[base+k] = (signed char)li;
		}
	    }
    }
    std::vector<unsigned char> valid( total, 0 );
    size_t nValid = 0, nPad = 0;
    for ( size_t idx=0; idx<total; idx++ )
    {
	if ( layerTarget[idx]>=0 )
	{
	    nValid++;
	    valid[idx] = 1;
	}
	else if ( layerSim[idx]>=0 )
	{
	    nPad++;
	    if ( prm.output_pads )
		valid[idx] = 1;
	}
    }
    if ( nValid<1 )
    {
	report = QStringLiteral("GeoStat：目的层内没有有效网格样点");
	return false;
    }

    //---- 趋势基线（可选低通滤波，同 BLI 的 Filter Trends） -------------
    std::vector<float> baseLn( total );
    for ( size_t i=0; i<total; i++ )
	baseLn[i] = std::isfinite(trend.ln_ai[i]) ? trend.ln_ai[i] : 0.f;
    if ( prm.filter_trends )
    {
	std::vector<float> tmp;
	for ( int il=0; il<ninl; il++ )
	    for ( int ic=0; ic<ncrl; ic++ )
	    {
		const size_t base = (size_t)( il*ncrl + ic )*(size_t)nz;
		lowPassTrace( &trend.ln_ai[base], nz, dt,
			      (double)prm.cutoff_hz, tmp );
		for ( int k=0; k<nz; k++ )
		    baseLn[base+k] = tmp[(size_t)k];
	    }
    }

    //---- 线性算子 ------------------------------------------------------
    std::vector<double> G, A, B;
    if ( !gsBuildOperators( nz, dt, wavelet, wavelet_shift, sigmaM, sigmaD,
			    prm.vario, G, A, B ) )
    {
	report = QStringLiteral("GeoStat：线性反演算子构建失败（Cholesky 分解失败）");
	return false;
    }
    std::vector<float> cTrace( total, 0.f );
    for ( int il=0; il<ninl; il++ )
	for ( int ic=0; ic<ncrl; ic++ )
	{
	    if ( !traceOk[(size_t)( il*ncrl + ic )] )
		continue;
	    const size_t base = (size_t)( il*ncrl + ic )*(size_t)nz;
	    for ( int i=0; i<nz; i++ )
	    {
		double acc = 0.0;
		const double* Ai = &A[(size_t)i*nz];
		for ( int j=0; j<nz; j++ )
		    acc += Ai[j]*(double)d[base+j];
		cTrace[base+i] = (float)acc;
	    }
	}

    //---- 井点观测：条件化 + PDF/相分类 + 云变换属性 --------------------
    const QString propKey = prm.prop_name.trimmed().toLower();
    const bool propIsVp = propKey==QStringLiteral("vp");
    const bool propIsRho = propKey==QStringLiteral("rho") ||
			   propKey==QStringLiteral("density") ||
			   propKey==QStringLiteral("dens");
    const bool propIsVs = propKey==QStringLiteral("vs");
    const bool propIsVpvs = propKey==QStringLiteral("vpvs") ||
			    propKey==QStringLiteral("vp/vs");
    const bool wantProp = propIsVp || propIsRho || propIsVs || propIsVpvs;
    struct GsObs
    {
	std::vector<int> il, ic, k;
	std::vector<double> m;
	std::vector<double> ai;
	std::vector<double> prop;
	std::vector<signed char> layer;
	std::vector<GsWellCol> cols;
	std::vector<double> pdfTarget;
	std::vector<double> aiTarget;
	QStringList namesUsed;
    } obs;
    std::vector<std::vector<double>> layerM( spans.size() );
    std::vector<std::vector<double>> layerAI( spans.size() );
    {
	QStringList wnlist = prm.cond_wells;
	if ( wnlist.isEmpty() )
	    GeoDevInv::listWellNames( wnlist );
	for ( const QString& wn : wnlist )
	{
	    WellAccess wa;
	    QString werr;
	    if ( !openWell( wn, wa, werr ) )
		continue;
	    const int il = (int)std::llround(
		(double)( wa.inl - grid.inl0 )/(double)grid.inlstep );
	    const int ic = (int)std::llround(
		(double)( wa.crl - grid.crl0 )/(double)grid.crlstep );
	    if ( il<0 || il>=ninl || ic<0 || ic>=ncrl )
		continue;
	    const size_t base = (size_t)( il*ncrl + ic )*(size_t)nz;
	    GsWellCol col;
	    col.il = il;
	    col.ic = ic;
	    col.obsStart = (int)obs.k.size();
	    for ( int k=0; k<nz; k++ )
	    {
		const double t = (double)grid.t0 + (double)k*dt;
		if ( t < (double)wa.coverT0-1e-6 || t > (double)wa.coverT1+1e-6 )
		    continue;
		const int li = (int)layerSim[base+k];
		if ( li<0 )
		    continue;
		SampleVals sv;
		sampleAt( wa, t, sv );
		if ( !sv.aiOk || !std::isfinite( (double)sv.ai ) || sv.ai<=0.f )
		    continue;
		const double lv = (double)baseLn[base+k];
		if ( !std::isfinite(lv) )
		    continue;
		const double mv = std::log( (double)sv.ai ) - lv;
		if ( !std::isfinite(mv) || std::fabs(mv)>1.5 )
		    continue;
		// 条件化观测（目的层 + 镶边层）
		obs.il.push_back( il );
		obs.ic.push_back( ic );
		obs.k.push_back( k );
		obs.m.push_back( mv );
		obs.ai.push_back( (double)sv.ai );
		obs.layer.push_back( (signed char)li );
		float pv = std::numeric_limits<float>::quiet_NaN();
		if ( wantProp )
		{
		    if ( propIsVp )		pv = sv.vp;
		    else if ( propIsRho )	pv = sv.rho;
		    else if ( propIsVs )	pv = sv.vs;
		    else if ( propIsVpvs )	pv = sv.ratio;
		}
		obs.prop.push_back( (double)pv );
		// PDF / 相统计与砂体阈值仅取目的层内井点
		if ( layerTarget[base+k]>=0 )
		{
		    obs.pdfTarget.push_back( mv );
		    obs.aiTarget.push_back( (double)sv.ai );
		    const int lti = (int)layerTarget[base+k];
		    if ( lti>=0 && lti<(int)layerM.size() )
		    {
			layerM[(size_t)lti].push_back( mv );
			layerAI[(size_t)lti].push_back( (double)sv.ai );
		    }
		}
	    }
	    col.obsCount = (int)obs.k.size() - col.obsStart;
	    if ( col.obsCount>0 )
	    {
		obs.cols.push_back( col );
		obs.namesUsed << wn;
	    }
	}
    }
    const int nObs = (int)obs.k.size();
    // 观测过多时按比例抽稀（控制 O(n^3) 求解）
    std::vector<unsigned char> useObs( (size_t)nObs, 1 );
    int nObsUse = nObs;
    if ( nObs>1200 )
    {
	const double stride = (double)nObs/1200.0;
	for ( int i=0; i<nObs; i++ )
	{
	    const bool keep = std::fabs( std::fmod( (double)i, stride ) )<1.0;
	    useObs[(size_t)i] = keep ? 1 : 0;
	    if ( !keep ) nObsUse--;
	}
	// 重建每列 obs 范围
	int cursor = 0;
	for ( GsWellCol& col : obs.cols )
	{
	    const int s0 = col.obsStart, s1 = col.obsStart + col.obsCount;
	    int cnt = 0;
	    for ( int i=s0; i<s1; i++ )
		if ( useObs[(size_t)i] ) cnt++;
	    col.obsStart = cursor;
	    col.obsCount = cnt;
	    cursor += cnt;
	}
    }
    //---- 相控 PDF：每层统计（全体 + 砂/泥两相） -------------------------
    struct GsPhasePdf
    {
	int	n = 0;
	double	mean = 0.0, sd = 1.0;
	std::vector<double> sortedZ;	// 相内标准化分位样本
    };
    struct GsLayerPdf
    {
	float	cutoff = 0.f;
	int	n = 0;
	double	mean = 0.0, sd = 1.0;
	std::vector<double> sortedZ;	// 层内标准化分位样本
	GsPhasePdf phase[2];		// [0]=砂 (AI<cutoff)，[1]=泥
    };
    std::vector<GsLayerPdf> lpdf( spans.size() );
    for ( size_t li=0; li<spans.size(); li++ )
    {
	GsLayerPdf& lp = lpdf[li];
	const std::vector<double>& raw = layerM[li];
	const std::vector<double>& aiRaw = layerAI[li];
	const int n = (int)raw.size();
	lp.n = n;
	if ( n<1 )
	    continue;
	double sum = 0.0;
	for ( double v : raw )
	    sum += v;
	lp.mean = sum/(double)n;
	double var = 0.0;
	for ( double v : raw )
	    var += (v-lp.mean)*(v-lp.mean);
	lp.sd = std::sqrt( var/(double)std::max(1,n) );
	if ( !(lp.sd>1e-12) )
	    lp.sd = 1e-9;
	lp.sortedZ.resize( (size_t)n );
	for ( int i=0; i<n; i++ )
	    lp.sortedZ[(size_t)i] = ( raw[(size_t)i]-lp.mean )/lp.sd;
	std::sort( lp.sortedZ.begin(), lp.sortedZ.end() );
	float cutoff = 0.f;
	if ( layers[li].sand_ai_cutoff>0.f )
	    cutoff = layers[li].sand_ai_cutoff;
	else if ( prm.sand_ai_cutoff>0.f )
	    cutoff = prm.sand_ai_cutoff;
	else if ( !aiRaw.empty() )
	{
	    std::vector<double> tmp = aiRaw;
	    std::sort( tmp.begin(), tmp.end() );
	    cutoff = (float)tmp[tmp.size()/2];
	}
	else
	    cutoff = (float)trendMean;
	lp.cutoff = std::max( 1.f, cutoff );
	spans[li].cutoff = lp.cutoff;
	for ( int i=0; i<n; i++ )
		lp.phase[ aiRaw[(size_t)i] < (double)lp.cutoff ? 0 : 1 ].n++;
	// 层内标准化残差（单位方差）；相控映射在此标准化空间进行
	std::vector<double> zraw( (size_t)n );
	for ( int i=0; i<n; i++ )
	    zraw[(size_t)i] = ( raw[(size_t)i]-lp.mean )/lp.sd;
	for ( int ph=0; ph<2; ph++ )
	{
	    GsPhasePdf& pp = lp.phase[ph];
	    if ( pp.n<1 )
		continue;
	    double s = 0.0;
	    for ( int i=0; i<n; i++ )
	    {
		const int ph2 = aiRaw[(size_t)i] < (double)lp.cutoff ? 0 : 1;
		if ( ph2==ph )
		    s += zraw[(size_t)i];
	    }
	    pp.mean = s/(double)pp.n;
	    double pv = 0.0;
	    for ( int i=0; i<n; i++ )
	    {
		const int ph2 = aiRaw[(size_t)i] < (double)lp.cutoff ? 0 : 1;
		if ( ph2!=ph )
		    continue;
		const double d = zraw[(size_t)i]-pp.mean;
		pv += d*d;
	    }
	    pp.sd = std::sqrt( pv/(double)std::max(1,pp.n) );
	    if ( !(pp.sd>1e-6) )
		pp.sd = 1e-6;
	    pp.sortedZ.resize( (size_t)pp.n );
	    int q = 0;
	    for ( int i=0; i<n; i++ )
	    {
		const int ph2 = aiRaw[(size_t)i] < (double)lp.cutoff ? 0 : 1;
		if ( ph2==ph )
		    pp.sortedZ[(size_t)q++] =
			( zraw[(size_t)i]-pp.mean )/pp.sd;
	    }
	    std::sort( pp.sortedZ.begin(), pp.sortedZ.end() );
	}
    }
    {
	// 兼容旧口径（第一层 / 汇总）
	const GsLayerPdf& lp0 = lpdf[0];
	int totSand = 0, totMud = 0;
	for ( const GsLayerPdf& lp : lpdf )
	{
	    totSand += lp.phase[0].n;
	    totMud += lp.phase[1].n;
	}
	res.n_layers = (int)spans.size();
	res.pdf_n = lp0.n;
	res.pdf_mean = (float)lp0.mean;
	res.pdf_std = (float)lp0.sd;
	res.sand_cutoff = lp0.cutoff;
	res.sand_n = totSand;
	res.mud_n = totMud;
	res.pad_n = (int)nPad;
	res.pdf_iters = prm.use_pdf_transform
		      ? std::max( 1, std::min( 5, prm.pdf_iters ) ) : 1;
	res.wells_used = obs.namesUsed.size();
	res.well_obs = nObsUse;
	res.sand_prob_mean = 0.f;	// 之后用实现统计覆盖
    }

    //---- 云变换：井点 AI → 属性 分箱条件分布 ---------------------------
    struct GsCloudBin
    {
	double	mean = 0.0, sd = 1.0;
	int	n = 0;
    };
    std::vector<GsCloudBin> cloud;
    double cloudAI0 = 0.0, cloudAI1 = 1.0;
    double propAllMean = 0.0, propAllSd = 1.0, propCorr = 0.0;
    int propN = 0;
    bool propOk = wantProp;
    if ( propOk )
    {
	std::vector<double> xa, yp;
	for ( size_t i=0; i<obs.ai.size(); i++ )
	{
	    if ( !std::isfinite( obs.prop[i] ) || obs.prop[i]<=0.0 )
		continue;
	    if ( obs.ai[i]<=0.0 )
		continue;
	    xa.push_back( obs.ai[i] );
	    yp.push_back( obs.prop[i] );
	}
	propN = (int)xa.size();
	if ( propN<16 )
	    propOk = false;
	else
	{
	    propAllMean = 0.0;
	    for ( double v : yp )
		propAllMean += v;
	    propAllMean /= (double)propN;
	    double sv2 = 0.0;
	    for ( double v : yp )
		sv2 += (v-propAllMean)*(v-propAllMean);
	    propAllSd = std::sqrt( sv2/(double)propN );
	    if ( !(propAllSd>1e-12) )
		propAllSd = 1.0;
	    double mx = 0.0, my = 0.0;
	    for ( int i=0; i<propN; i++ )
	    {
		mx += xa[(size_t)i];
		my += yp[(size_t)i];
	    }
	    mx /= (double)propN;
	    my /= (double)propN;
	    double sxx = 0.0, syy = 0.0, sxy = 0.0;
	    for ( int i=0; i<propN; i++ )
	    {
		const double dx = xa[(size_t)i]-mx;
		const double dy = yp[(size_t)i]-my;
		sxx += dx*dx;
		syy += dy*dy;
		sxy += dx*dy;
	    }
	    if ( sxx>0.0 && syy>0.0 )
		propCorr = sxy/std::sqrt( sxx*syy );
	    cloudAI0 = xa[0];
	    cloudAI1 = xa[0];
	    for ( double v : xa )
	    {
		cloudAI0 = std::min( cloudAI0, v );
		cloudAI1 = std::max( cloudAI1, v );
	    }
	    if ( cloudAI1<=cloudAI0 )
		cloudAI1 = cloudAI0 + 1.0;
	    const int nb = std::max( 4, std::min( 64, prm.prop_bins ) );
	    cloud.assign( (size_t)nb, GsCloudBin() );
	    std::vector<int> bcnt( (size_t)nb, 0 );
	    std::vector<double> bsum( (size_t)nb, 0.0 );
	    auto binOf = [&]( double aiv )
	    {
		int b = (int)std::floor( ( aiv-cloudAI0 )/
					 ( cloudAI1-cloudAI0 )*(double)nb );
		return std::max( 0, std::min( nb-1, b ) );
	    };
	    for ( int i=0; i<propN; i++ )
	    {
		const int b = binOf( xa[(size_t)i] );
		bcnt[(size_t)b]++;
		bsum[(size_t)b] += yp[(size_t)i];
	    }
	    for ( int b=0; b<nb; b++ )
	    {
		cloud[(size_t)b].n = bcnt[(size_t)b];
		if ( bcnt[(size_t)b]>0 )
		    cloud[(size_t)b].mean = bsum[(size_t)b]/(double)bcnt[(size_t)b];
	    }
	    for ( int b=0; b<nb; b++ )
	    {
		if ( bcnt[(size_t)b]<1 )
		    continue;
		double vv = 0.0;
		for ( int i=0; i<propN; i++ )
		{
		    if ( binOf( xa[(size_t)i] )!=b )
			continue;
		    const double d = yp[(size_t)i]-cloud[(size_t)b].mean;
		    vv += d*d;
		}
		cloud[(size_t)b].sd = std::sqrt( vv/(double)bcnt[(size_t)b] );
		if ( !(cloud[(size_t)b].sd>1e-12) )
		    cloud[(size_t)b].sd = propAllSd*0.5;
	    }
	    // 空箱用最近非空箱填充，开头无前驱用全局均值
	    int lastGood = -1;
	    for ( int b=0; b<nb; b++ )
	    {
		if ( bcnt[(size_t)b]>0 )
		{
		    lastGood = b;
		    continue;
		}
		if ( lastGood>=0 )
		    cloud[(size_t)b] = cloud[(size_t)lastGood];
		else
		{
		    cloud[(size_t)b].mean = propAllMean;
		    cloud[(size_t)b].sd = propAllSd;
		}
	    }
	    res.prop_name = propIsVp ? QStringLiteral("Vp") :
			    propIsRho ? QStringLiteral("Density") :
			    propIsVs ? QStringLiteral("Vs") : QStringLiteral("VpVs");
	    res.prop_bins = (int)cloud.size();
	    res.prop_n = propN;
	    res.prop_corr = (float)propCorr;
	}
    }

    //---- 井点克里金条件化矩阵 ------------------------------------------
    const double rz = std::max( 0.05, (double)prm.vario.range_v_ms/1000.0/dt );
    const double ril = std::max( 0.05, (double)prm.vario.range_inl_tr );
    const double rcrl = std::max( 0.05, (double)prm.vario.range_crl_tr );
    const double expF = clampD( prm.vario.exp_frac, 0.0, 1.0 );
    const double nugF = clampD( prm.vario.nugget_frac, 0.0, 0.95 );
    const double obsReg = 0.02;	// 测井观测噪声（相对先验方差）
    std::vector<double> krigL;
    bool krigOk = prm.condition_wells && nObsUse>0 && nObsUse<=1200;
    std::vector<int> obsMap;	// compact obs -> original index
    if ( krigOk )
    {
	obsMap.reserve( (size_t)nObsUse );
	std::vector<int> oil, oic, okk;
	std::vector<double> om;
	oil.reserve( (size_t)nObsUse );
	oic.reserve( (size_t)nObsUse );
	okk.reserve( (size_t)nObsUse );
	om.reserve( (size_t)nObsUse );
	for ( int i=0; i<nObs; i++ )
	{
	    if ( !useObs[(size_t)i] ) continue;
	    obsMap.push_back( i );
	    oil.push_back( obs.il[(size_t)i] );
	    oic.push_back( obs.ic[(size_t)i] );
	    okk.push_back( obs.k[(size_t)i] );
	    om.push_back( obs.m[(size_t)i] );
	}
	krigL.assign( (size_t)nObsUse*(size_t)nObsUse, 0.0 );
	for ( int i=0; i<nObsUse; i++ )
	    for ( int j=0; j<=i; j++ )
	    {
		const double c = (1.0-nugF)
		    *gsCorr1D( std::abs( oil[i]-oil[j] ), ril, expF )
		    *gsCorr1D( std::abs( oic[i]-oic[j] ), rcrl, expF )
		    *gsCorr1D( std::abs( okk[i]-okk[j] ), rz, expF );
		double v = c;
		if ( i==j ) v += nugF + obsReg;
		krigL[(size_t)i*nObsUse + j] = v;
		krigL[(size_t)j*nObsUse + i] = v;
	    }
	if ( !choleskyFactor( nObsUse, krigL ) )
	    krigOk = false;
    }

    //---- 生成多实现 ----------------------------------------------------
    const size_t targetStride = (size_t)nz;
    std::vector<std::vector<float>> aiReal( (size_t)nreal );
    std::vector<float> rankScore( (size_t)nreal, 0.f );
    std::vector<float> rankResid( (size_t)nreal, 0.f );
    std::vector<float> rankSand( (size_t)nreal, 0.f );
    std::vector<double> synAcc( (size_t)targetStride, 0.0 );
    double sumSynPct = 0.0, sumResPct = 0.0, sumCorr = 0.0;
    int rankBest = 0;
    double bestScore = -1e300;
    std::vector<float> field, tmpSyn( (size_t)nz ), tmpRes( (size_t)nz );
    std::vector<float> tmpWav( (size_t)nz );
    std::vector<double> workW( (size_t)nObsUse, 0.0 );
    std::vector<double> workB( (size_t)targetStride, 0.0 );
    std::vector<float> auxField;
    std::vector<double> propSum, propSumSq;
    std::vector<unsigned char> propCnt;
    if ( propOk )
    {
	propSum.assign( total, 0.0 );
	propSumSq.assign( total, 0.0 );
	propCnt.assign( total, 0 );
    }

    //---- v3 非线性 MCMC：活动样点 / 相先验 / 退火调度 -----------------
    bool mcOn = prm.mcmc.enable && !lpdf.empty();
    std::vector<size_t> mcActive;
    if ( mcOn )
    {
	mcActive.reserve( nValid );
	for ( size_t i=0; i<total; i++ )
	    if ( valid[i] && layerSim[i]>=0 )
		mcActive.push_back( i );
	if ( mcActive.empty() )
	    mcOn = false;
    }
    const int mcIters = mcOn
	? std::max( 1, std::min( 64, prm.mcmc.n_iters ) ) : 0;
    const int mcNProp = mcOn
	? ( prm.mcmc.proposals_per_iter>0
	    ? std::max( 100, prm.mcmc.proposals_per_iter )
	    : (int)std::min<size_t>( 200000,
		  std::max<size_t>( 2000, mcActive.size()/20 ) ) )
	: 0;
    const double mcT0 = mcOn ? std::max( 0.01f, prm.mcmc.temp_begin ) : 0.0;
    const double mcT1 = mcOn
	? std::clamp( (double)prm.mcmc.temp_end, 0.001, mcT0 ) : 0.0;
    const int mcWLen = (int)wavelet.size() + 2;
    const double mcSig2 = 2.0*sigmaM*sigmaM;
    const double mcD2 = 2.0*sigmaD*sigmaD;
    std::vector<float> mcRes;
    if ( mcOn ) mcRes.assign( total, 0.f );
    long long mcProp = 0, mcAcc = 0, mcFlip = 0;
    double mcE0 = 0.0, mcE1 = 0.0;

    for ( int r=0; r<nreal; r++ )
    {
	GsRng rng( (unsigned long long)prm.seed*1000003ull +
		   (unsigned long long)r*7919ull + 17ull );
	gsGenerateField( field, ninl, ncrl, nz, dt, prm.vario, rng );
	for ( size_t i=0; i<total; i++ )
	    field[i] = (float)( sigmaM*(double)field[i] );
	if ( propOk )
	{
	    GsRng rng2( (unsigned long long)prm.seed*1000003ull +
			(unsigned long long)r*7919ull + 7777ull );
	    gsGenerateField( auxField, ninl, ncrl, nz, dt, prm.vario, rng2 );
	}

	// 逐道贝叶斯线性地震条件化：m ← B·m + A·d
	for ( int il=0; il<ninl; il++ )
	    for ( int ic=0; ic<ncrl; ic++ )
	    {
		if ( !traceOk[(size_t)( il*ncrl + ic )] )
		    continue;
		const size_t base = (size_t)( il*ncrl + ic )*(size_t)nz;
		for ( int i=0; i<nz; i++ )
		{
		    double acc = (double)cTrace[base+i];
		    const double* Bi = &B[(size_t)i*nz];
		    for ( int j=0; j<nz; j++ )
			acc += Bi[j]*(double)field[base+j];
		    workB[(size_t)i] = acc;
		}
		for ( int i=0; i<nz; i++ )
		    field[base+i] = (float)std::max( -1.0, std::min( 1.0,
						workB[(size_t)i] ) );
	    }

	// 井点简单克里金校正
	if ( krigOk )
	{
	    const int nobs = nObsUse;
	    for ( int i=0; i<nobs; i++ )
	    {
		const int oi = obsMap[(size_t)i];
		const size_t base = (size_t)( obs.il[(size_t)oi]*ncrl +
					      obs.ic[(size_t)oi] )*(size_t)nz;
		const double pred = (double)field[base + obs.k[(size_t)oi]];
		workW[(size_t)i] = obs.m[(size_t)oi] - pred;
	    }
	    std::vector<double> rhs = workW;
	    choleskySolve( nobs, krigL, rhs.data(), workW.data() );
	    std::vector<double> wz( (size_t)nz ), gw( (size_t)nz );
	    for ( const GsWellCol& col : obs.cols )
	    {
		if ( col.obsCount<=0 ) continue;
		std::fill( wz.begin(), wz.end(), 0.0 );
		for ( int q=0; q<col.obsCount; q++ )
		{
		    const int idx = col.obsStart + q;
		    if ( idx<0 || idx>=nobs ) continue;
		    const int oi = obsMap[(size_t)idx];
		    wz[(size_t)obs.k[(size_t)oi]] += workW[(size_t)idx];
		}
		for ( int k=0; k<nz; k++ )
		{
		    double acc = 0.0;
		    for ( int kp=0; kp<nz; kp++ )
			if ( wz[(size_t)kp]!=0.0 )
			    acc += wz[(size_t)kp]*
				gsCorr1D( std::abs(k-kp), rz, expF );
		    gw[(size_t)k] = (1.0-nugF)*acc;
		}
		for ( int il=0; il<ninl; il++ )
		{
		    const double c1 = gsCorr1D( std::abs(il-col.il), ril, expF );
		    if ( c1<1e-6 ) continue;
		    for ( int ic=0; ic<ncrl; ic++ )
		    {
			const double c2 = gsCorr1D( std::abs(ic-col.ic), rcrl, expF );
			const double lat = c1*c2;
			if ( lat<1e-7 ) continue;
			const size_t base = (size_t)( il*ncrl + ic )*(size_t)nz;
			for ( int k=0; k<nz; k++ )
			    field[base+k] += (float)( lat*gw[(size_t)k] );
		    }
		}
	    }
	}

	// 相控 PDF 分位数映射 + 地震再条件化交替（Gibbs 式交替 pdf_iters 次）
	const int pdfIter = prm.use_pdf_transform ? res.pdf_iters : 1;
	const double invSqrt2 = 0.70710678118654752;
	for ( int iter=0; iter<pdfIter; iter++ )
	{
	    if ( prm.use_pdf_transform )
	    {
		for ( size_t idx=0; idx<total; idx++ )
		{
		    const int li = (int)layerSim[idx];
		    if ( li<0 )
			continue;
		    const GsLayerPdf& lp = lpdf[(size_t)li];
		    if ( lp.n<16 )
			continue;
		    const double mcur = (double)field[idx];
		    const double zi = clampD( mcur/std::max(1e-9,sigmaM),
					      -4.0, 4.0 );
		    const double trendAI = std::exp( clampD(
			(double)baseLn[idx], -30.0, 40.0 ) );
		    const bool isSand = trendAI*std::exp( clampD( mcur, -0.8, 0.8 ) )
					< (double)lp.cutoff;
		    const int ph = isSand ? 0 : 1;
		    double qv = zi;
		    const GsPhasePdf& pp = lp.phase[ph];
		    if ( prm.multi_phase_pdf && pp.n>=16 )
		    {
			const double zl = ( zi-pp.mean )/
					  std::max( 1e-9, pp.sd );
			double p = 0.5*std::erfc( -zl*invSqrt2 );
			p = clampD( p, 0.5/(double)pp.n,
				    1.0-0.5/(double)pp.n );
			const double pos = p*(double)(pp.n-1);
			const int i0 = std::min( pp.n-2,
						 (int)std::floor(pos) );
			const double fr = pos-(double)i0;
			const double qz =
			    pp.sortedZ[(size_t)i0]*(1.0-fr) +
			    pp.sortedZ[(size_t)std::min(pp.n-1,i0+1)]*fr;
			qv = pp.mean + pp.sd*qz;
		    }
		    else
		    {
			const int np = lp.n;
			double p = 0.5*std::erfc( -zi*invSqrt2 );
			p = clampD( p, 0.5/(double)np,
				    1.0-0.5/(double)np );
			const double pos = p*(double)(np-1);
			const int i0 = std::min( np-2,
						 (int)std::floor(pos) );
			const double fr = pos-(double)i0;
			qv = lp.sortedZ[(size_t)i0]*(1.0-fr) +
			     lp.sortedZ[(size_t)std::min(np-1,i0+1)]*fr;
		    }
		    field[idx] = (float)( sigmaM*clampD( qv, -4.0, 4.0 ) );
		}
	    }
	    // 逐道地震再条件化：在 PDF/井点约束与地震拟合之间折中
	    for ( int il=0; il<ninl; il++ )
		for ( int ic=0; ic<ncrl; ic++ )
		{
		    if ( !traceOk[(size_t)( il*ncrl + ic )] )
			continue;
		    const size_t base = (size_t)( il*ncrl + ic )*(size_t)nz;
		    for ( int i=0; i<nz; i++ )
		    {
			double acc = (double)cTrace[base+i];
			const double* Bi = &B[(size_t)i*nz];
			for ( int j=0; j<nz; j++ )
			    acc += Bi[j]*(double)field[base+j];
			workB[(size_t)i] = acc;
		    }
		    for ( int i=0; i<nz; i++ )
			field[base+i] = (float)std::max( -1.0, std::min( 1.0,
							workB[(size_t)i] ) );
		}
	}

	//---- v3 非线性 MCMC：相翻转 + 相内扰动 + 几何退火 ----------------
	if ( mcOn )
	{
	    // 当前实现的地震残差（G·m），MCMC 中按列增量更新
	    for ( int il=0; il<ninl; il++ )
		for ( int ic=0; ic<ncrl; ic++ )
		{
		    if ( !traceOk[(size_t)( il*ncrl + ic )] )
			continue;
		    const size_t base = (size_t)( il*ncrl + ic )*(size_t)nz;
		    for ( int i=0; i<nz; i++ )
		    {
			double acc = 0.0;
			const double* Gi = &G[(size_t)i*nz];
			for ( int j=0; j<nz; j++ )
			    acc += Gi[j]*(double)field[base+j];
			mcRes[base+i] = (float)( d[base+i] - (float)acc );
		    }
		}
	    auto mcEnergy = [&]() -> double
	    {
		double e = 0.0;
		for ( size_t idx : mcActive )
		    e += (double)mcRes[idx]*(double)mcRes[idx]/mcD2;
		return e/(double)mcActive.size();
	    };
	    mcE0 += mcEnergy();

	    GsRng mcrng( prm.mcmc.seed
		     ? (unsigned long long)prm.mcmc.seed*7919ull + (unsigned long long)r*104729ull + 31ull
		     : (unsigned long long)prm.seed*1000003ull +
		       (unsigned long long)r*7919ull + 9901ull );
	    for ( int it=0; it<mcIters; it++ )
	    {
		const double frac = mcIters>1 ?
				    (double)it/(double)(mcIters-1) : 1.0;
		const double temp = mcT0*std::pow( mcT1/mcT0, frac );
		for ( int ip=0; ip<mcNProp; ip++ )
		{
		    const size_t idx = mcActive[
			(std::size_t)( mcrng.uniform()*(double)mcActive.size() ) ];
		    const int k = (int)( idx % (size_t)nz );
		    const size_t tr = idx/(size_t)nz;
		    const int il = (int)( tr/(size_t)ncrl );
		    const int ic = (int)( tr%(size_t)ncrl );
		    const size_t base = tr*(size_t)nz;
		    const int li = (int)layerSim[idx];
		    const GsLayerPdf& lp = lpdf[(size_t)li];
		    const double mold = (double)field[idx];
		    const double thr = std::log( std::max( 1.f, lp.cutoff ) ) -
				       (double)baseLn[idx];
		    const int phOld = mold<thr ? 0 : 1;
		    double mnew = mold;
		    bool flip = false;
		    if ( mcrng.uniform()<0.35 )
		    {
			// 离散相翻转：从目标相的分位样本抽 m
			const int phNew = 1-phOld;
			const GsPhasePdf& pp = lp.phase[phNew];
			double zval = mcrng.normal();
			if ( pp.n>=16 )
			{
			    const double u = std::clamp( mcrng.uniform(),
					  0.5/(double)pp.n,
					  1.0-0.5/(double)pp.n );
			    const double pos = u*(double)(pp.n-1);
			    const int i0 = std::min( pp.n-2,
					     (int)std::floor(pos) );
			    const double fr = pos-(double)i0;
			    const double qz = pp.sortedZ[(size_t)i0]*(1.0-fr) +
					      pp.sortedZ[(size_t)std::min(
						  pp.n-1,i0+1)]*fr;
			    zval = pp.mean + pp.sd*qz;
			}
			mnew = sigmaM*( lp.mean + lp.sd*zval );
			mnew = phNew==0 ? std::min( mnew, thr-0.01 )
					: std::max( mnew, thr+0.01 );
			mnew = clampD( mnew, -1.0, 1.0 );
			flip = true;
		    }
		    else
		    {
			mnew = clampD( mold + (double)prm.mcmc.step_scale*
				       sigmaM*mcrng.normal(), -1.0, 1.0 );
		    }
		    const double dm = mnew-mold;
		    if ( std::fabs(dm)<1e-9 )
			continue;
		    const int s0 = std::max( 0, k-mcWLen );
		    const int s1 = std::min( nz-1, k+mcWLen );
		    int nAff = 0;
		    double dE = 0.0;
		    for ( int s=s0; s<=s1; s++ )
		    {
			const double g = G[(size_t)s*nz + (size_t)k];
			if ( g==0.0 ) continue;
			const double dsyn = g*dm;
			const double rv = (double)mcRes[base+(size_t)s];
			dE += ( -2.0*rv*dsyn + dsyn*dsyn )/mcD2;
			nAff++;
		    }
		    if ( nAff<1 ) continue;
		    dE /= (double)nAff;

		    // 高斯先验 + 6 邻域马尔可夫平滑（同一变差函数尺度）
		    dE += (double)prm.mcmc.prior_weight*
			  ( mnew*mnew - mold*mold )/mcSig2;
		    double nbSum = 0.0;
		    int nNb = 0;
		    auto addNb = [&]( size_t ni )
		    {
			if ( !valid[ni] ) return;
			const double mv = (double)field[ni];
			nbSum += (mnew-mv)*(mnew-mv) - (mold-mv)*(mold-mv);
			nNb++;
		    };
		    if ( k>0 ) addNb( idx-1 );
		    if ( k<nz-1 ) addNb( idx+1 );
		    if ( il>0 ) addNb( idx-(size_t)ncrl*(size_t)nz );
		    if ( il<ninl-1 ) addNb( idx+(size_t)ncrl*(size_t)nz );
		    if ( ic>0 ) addNb( idx-(size_t)nz );
		    if ( ic<ncrl-1 ) addNb( idx+(size_t)nz );
		    if ( nNb>0 )
			dE += (double)prm.mcmc.prior_weight*nbSum/
			      ( (double)nNb*mcSig2 );

		    // 相先验（井点相比例，避免相比例漂移）
		    if ( lp.n>0 )
		    {
			const int phNew = mnew<thr ? 0 : 1;
			const double pOld = std::max( 0.02,
			    (double)lp.phase[phOld].n/(double)lp.n );
			const double pNew = std::max( 0.02,
			    (double)lp.phase[phNew].n/(double)lp.n );
			dE += (double)prm.mcmc.facies_weight*
			      ( -std::log(pNew) + std::log(pOld) );
		    }
		    mcProp++;
		    if ( dE<=0.0 || mcrng.uniform()<
				    std::exp( -dE/std::max(1e-6,temp) ) )
		    {
			field[idx] = (float)mnew;
			for ( int s=s0; s<=s1; s++ )
			{
			    const double g = G[(size_t)s*nz + (size_t)k];
			    if ( g!=0.0 )
				mcRes[base+(size_t)s] -=
				    (float)( g*dm );
			}
			mcAcc++;
			if ( flip ) mcFlip++;
		    }
		}
	    }
	    // 末次地震条件化：MCMC 扰动中只有地震零空间部分保留下来
	    for ( int il=0; il<ninl; il++ )
		for ( int ic=0; ic<ncrl; ic++ )
		{
		    if ( !traceOk[(size_t)( il*ncrl + ic )] )
			continue;
		    const size_t base = (size_t)( il*ncrl + ic )*(size_t)nz;
		    for ( int i=0; i<nz; i++ )
		    {
			double acc = (double)cTrace[base+i];
			const double* Bi = &B[(size_t)i*nz];
			for ( int j=0; j<nz; j++ )
			    acc += Bi[j]*(double)field[base+j];
			workB[(size_t)i] = acc;
		    }
		    for ( int i=0; i<nz; i++ )
			field[base+i] = (float)clampD( workB[(size_t)i], -1.0, 1.0 );
		    for ( int i=0; i<nz; i++ )
		    {
			double acc = 0.0;
			const double* Gi = &G[(size_t)i*nz];
			for ( int j=0; j<nz; j++ )
			    acc += Gi[j]*(double)field[base+j];
			mcRes[base+i] = (float)( d[base+i] - (float)acc );
		    }
		}
	    mcE1 += mcEnergy();
	}

	// 生成 AI 与逐道统计
	aiReal[(size_t)r].assign( total, nanf );
	double sumSeis2=0.0, sumSyn2=0.0, sumRes2=0.0;
	size_t nStat=0;
	double corrSum=0.0;
	int corrN=0;
	long sandCnt=0, sandTot=0;
	for ( int il=0; il<ninl; il++ )
	    for ( int ic=0; ic<ncrl; ic++ )
	    {
		if ( !traceOk[(size_t)( il*ncrl + ic )] )
		    continue;
		const size_t base = (size_t)( il*ncrl + ic )*(size_t)nz;
		// 合成地震与残差（G·m；MCMC 打开时复用增量更新的残差）
		for ( int i=0; i<nz; i++ )
		{
		    if ( !mcOn )
		    {
			double acc = 0.0;
			const double* Gi = &G[(size_t)i*nz];
			for ( int j=0; j<nz; j++ )
			    acc += Gi[j]*(double)field[base+j];
			tmpSyn[(size_t)i] = (float)acc;
		    }
		    else
			tmpSyn[(size_t)i] = d[base+i]-mcRes[base+i];
		    tmpRes[(size_t)i] = d[base+i]-tmpSyn[(size_t)i];
		}
		double td=0.0, ts=0.0;
		int ntc=0;
		for ( int k=0; k<nz; k++ )
		{
		    if ( !valid[base+k] ) continue;
		    const size_t sidx = base+k;
		    const int li2 = (int)layerSim[sidx];
		    const double cutv = li2>=0
			? (double)lpdf[(size_t)li2].cutoff
			: (double)res.sand_cutoff;
		    const double mfin = clampD( (double)field[base+k], -0.8, 0.8 );
		    const double treAI = std::exp( clampD(
			(double)baseLn[base+k], -30.0, 40.0 ) );
		    double aiv = treAI*std::exp( mfin );
		    if ( !std::isfinite(aiv) || aiv<=0.0 )
			aiv = treAI;
		    if ( prm.ai_min_limit>0.f || prm.ai_max_limit>0.f )
		    {
			const double lo = prm.ai_min_limit>0.f ?
					  (double)prm.ai_min_limit : 0.0;
			const double hi = prm.ai_max_limit>0.f ?
					  (double)prm.ai_max_limit : 1e30;
			aiv = clampD( aiv, lo, hi );
		    }
		    aiReal[(size_t)r][sidx] = (float)aiv;
		    // 云变换协模拟：由 AI 实现 + 辅助随机场抽属性
		    if ( propOk )
		    {
			const int nb = (int)cloud.size();
			int b = (int)std::floor( ( aiv-cloudAI0 )/
					( cloudAI1-cloudAI0 )*(double)nb );
			b = std::max( 0, std::min( nb-1, b ) );
			const GsCloudBin& cb = cloud[(size_t)b];
			const double z2 = clampD( (double)auxField[sidx],
						  -4.0, 4.0 );
			double pv = cb.mean + cb.sd*z2;
			if ( !std::isfinite(pv) || pv<=0.0 )
			    pv = std::max( 1e-6, cb.mean );
			propSum[sidx] += pv;
			propSumSq[sidx] += pv*pv;
			propCnt[sidx]++;
		    }
		    const float sv = tmpSyn[(size_t)k];
		    const float rv = tmpRes[(size_t)k];
		    const float dv = d[base+k];
		    sumSeis2 += (double)dv*(double)dv;
		    sumSyn2 += (double)sv*(double)sv;
		    sumRes2 += (double)rv*(double)rv;
		    nStat++;
		    if ( aiv < cutv ) sandCnt++;
		    sandTot++;
		    td += (double)dv;
		    ts += (double)sv;
		    ntc++;
		}
		if ( ntc>=8 )
		{
		    const double md=td/(double)ntc, ms=ts/(double)ntc;
		    double vd=0.0, vs=0.0, cv=0.0;
		    for ( int k=0; k<nz; k++ )
		    {
			if ( !valid[base+k] ) continue;
			const double dd = (double)d[base+k]-md;
			const double ss = (double)tmpSyn[(size_t)k]-ms;
			vd += dd*dd; vs += ss*ss; cv += dd*ss;
		    }
		    if ( vd>1e-18 && vs>1e-18 )
		    {
			corrSum += cv/std::sqrt( vd*vs );
			corrN++;
		    }
		}
	    }
	if ( nStat<1 ) continue;
	const double seisRms2 = sumSeis2/(double)nStat;
	const double synPct = 100.0*std::sqrt( sumSyn2/(double)nStat )/
			      std::max( 1e-9, std::sqrt(seisRms2) );
	const double residPct = 100.0*std::sqrt( sumRes2/(double)nStat )/
				std::max( 1e-9, std::sqrt(seisRms2) );
	const double corr = corrN>0 ? corrSum/(double)corrN : 0.0;
	rankScore[(size_t)r] = (float)corr;
	rankResid[(size_t)r] = (float)residPct;
	rankSand[(size_t)r] = sandTot>0 ?
			      (float)(100.0*(double)sandCnt/(double)sandTot) : 0.f;
	sumSynPct += synPct;
	sumResPct += residPct;
	sumCorr += corr;
	if ( corr>bestScore || rankBest<0 )
	{
	    bestScore = corr;
	    rankBest = r;
	}
	if ( progress )
	    progress( r+1, nreal );
    }

    //---- 统计体：均值/标准差/P10/P50/P90/砂体概率 ---------------------
    res.n_realizations = nreal;
    res.mcmc_on = mcOn;
    if ( mcOn )
    {
	res.mcmc_iters = mcIters;
	res.mcmc_proposals = mcProp;
	res.mcmc_accepted = mcAcc;
	res.mcmc_flips = mcFlip;
	res.mcmc_accept_rate = mcProp>0 ?
		(double)mcAcc/(double)mcProp : 0.0;
	res.mcmc_energy0 = mcE0/(double)nreal;
	res.mcmc_energy1 = mcE1/(double)nreal;
	res.mcmc_temp0 = mcT0;
	res.mcmc_temp1 = mcT1;
    }
    res.mean_ai.assign( total, nanf );
    res.std_ai.assign( total, nanf );
    res.p10.assign( total, nanf );
    res.p50.assign( total, nanf );
    res.p90.assign( total, nanf );
    res.sand_prob.assign( total, nanf );
    double meanSum = 0.0, stdSum = 0.0, p10Sum = 0.0, p50Sum = 0.0,
	   p90Sum = 0.0, spSum = 0.0;
    size_t statN = 0;
    std::vector<float> vals( (size_t)nreal );
    for ( size_t idx=0; idx<total; idx++ )
    {
	if ( !valid[idx] )
	    continue;
	int n = 0;
	for ( int r=0; r<nreal; r++ )
	{
	    const float v = aiReal[(size_t)r][idx];
	    if ( std::isfinite(v) )
		vals[(size_t)n++] = v;
	}
	if ( n<1 ) continue;
	std::sort( vals.begin(), vals.begin()+n );
	double mean = 0.0;
	for ( int i=0; i<n; i++ ) mean += (double)vals[(size_t)i];
	mean /= (double)n;
	double var = 0.0;
	for ( int i=0; i<n; i++ )
	{
	    const double dv = (double)vals[(size_t)i]-mean;
	    var += dv*dv;
	}
	const double sd = std::sqrt( var/(double)n );
	auto pct = [&]( double p )
	{
	    const double pos = p*(double)(n-1);
	    const int i0 = std::min( n-1, (int)std::floor(pos) );
	    const int i1 = std::min( n-1, i0+1 );
	    const double fr = pos-(double)i0;
	    return (double)vals[(size_t)i0]*(1.0-fr) +
		   (double)vals[(size_t)i1]*fr;
	};
	const double p10 = pct( 0.10 ), p50 = pct( 0.50 ), p90 = pct( 0.90 );
	int sc = 0;
	{
	    double cutv = (double)res.sand_cutoff;
	    if ( layerSim[idx]>=0 )
		cutv = (double)lpdf[(size_t)layerSim[idx]].cutoff;
	    for ( int i=0; i<n; i++ )
		if ( (double)vals[(size_t)i] < cutv ) sc++;
	}
	const double sp = (double)sc/(double)n;
	res.mean_ai[idx] = (float)mean;
	res.std_ai[idx] = (float)sd;
	res.p10[idx] = (float)p10;
	res.p50[idx] = (float)p50;
	res.p90[idx] = (float)p90;
	res.sand_prob[idx] = (float)sp;
	meanSum += mean; stdSum += sd;
	p10Sum += p10; p50Sum += p50; p90Sum += p90; spSum += sp;
	statN++;
    }
    res.sand_prob_mean = statN>0 ? (float)( spSum/(double)statN ) : 0.f;

    //---- 协模拟属性统计体（均值/标准差） -------------------------------
    if ( propOk && !propCnt.empty() )
    {
	res.prop_mean.assign( total, nanf );
	res.prop_std.assign( total, nanf );
	double pmSum = 0.0, psSum = 0.0;
	size_t pmN = 0;
	for ( size_t idx=0; idx<total; idx++ )
	{
	    const int c = (int)propCnt[idx];
	    if ( c<1 )
		continue;
	    const double mean = propSum[idx]/(double)c;
	    double var = propSumSq[idx]/(double)c - mean*mean;
	    if ( var<0.0 )
		var = 0.0;
	    const double sd = std::sqrt( var );
	    res.prop_mean[idx] = (float)mean;
	    res.prop_std[idx] = (float)sd;
	    pmSum += mean;
	    psSum += sd;
	    pmN++;
	}
	if ( pmN>0 )
	{
	    res.prop_mean_all = (float)( pmSum/(double)pmN );
	    res.prop_std_all = (float)( psSum/(double)pmN );
	}
    }

    //---- Best 实现及其合成/残差 ---------------------------------------
    res.best_ai = aiReal[(size_t)rankBest];
    res.best_synthetic.assign( total, 0.f );
    res.best_residual.assign( total, 0.f );
    {
	const std::vector<float>& bai = res.best_ai;
	for ( int il=0; il<ninl; il++ )
	    for ( int ic=0; ic<ncrl; ic++ )
	    {
		if ( !traceOk[(size_t)( il*ncrl + ic )] )
		    continue;
		const size_t base = (size_t)( il*ncrl + ic )*(size_t)nz;
		std::vector<float> mm( (size_t)nz, 0.f );
		for ( int k=0; k<nz; k++ )
		{
		    if ( valid[base+k] )
			mm[(size_t)k] = (float)( std::log(
			    std::max( 1.0, (double)bai[base+k] ) ) -
			    (double)baseLn[base+k] );
		}
		for ( int i=0; i<nz; i++ )
		{
		    double acc = 0.0;
		    const double* Gi = &G[(size_t)i*nz];
		    for ( int j=0; j<nz; j++ )
			acc += Gi[j]*(double)mm[(size_t)j];
		    res.best_synthetic[base+i] = (float)acc;
		    res.best_residual[base+i] = d[base+i]-(float)acc;
		}
	    }
    }

    //---- Ranking 排序 --------------------------------------------------
    res.ranking.resize( (size_t)nreal );
    for ( int r=0; r<nreal; r++ )
	res.ranking[(size_t)r] = r;
    std::sort( res.ranking.begin(), res.ranking.end(),
	       [&]( int a, int b )
	       {
		   if ( rankScore[(size_t)a] != rankScore[(size_t)b] )
		       return rankScore[(size_t)a] > rankScore[(size_t)b];
		   return rankResid[(size_t)a] < rankResid[(size_t)b];
	       } );
    res.rank_scores = rankScore;
    res.rank_resid_pct = rankResid;
    res.rank_sand_frac = rankSand;

    //---- 井点质控（与 BLI 同口径，使用平均 AI） ------------------------
    double wellCorr = 0.0, wellRmse = 0.0;
    int wellN = 0;
    if ( tie && tie->ok && !tie->ai.empty() && tie->dt>0.f )
    {
	const int bil = std::max( 0, std::min( ninl-1,
	    (int)std::llround( (double)(tie->inl - grid.inl0) /
			       (double)grid.inlstep ) ) );
	const int bic = std::max( 0, std::min( ncrl-1,
	    (int)std::llround( (double)(tie->crl - grid.crl0) /
			       (double)grid.crlstep ) ) );
	const size_t base = (size_t)( bil*ncrl + bic )*(size_t)nz;
	const int tnz = (int)tie->ai.size();
	const double tTie0 = tie->time.empty() ? 0.0 : (double)tie->time[0];
	const double tTieDt = (double)tie->dt;
	std::vector<double> xv, yv;
	for ( int k=0; k<nz; k++ )
	{
	    if ( !valid[base+k] ) continue;
	    const double t = (double)grid.t0 + (double)k*dt;
	    const double pos = (t - tTie0)/tTieDt;
	    if ( pos<0.0 || pos>(double)(tnz-1) ) continue;
	    const int i0 = std::min( tnz-1, (int)std::floor(pos) );
	    const int i1 = std::min( tnz-1, i0+1 );
	    const double fr = pos-(double)i0;
	    const double wv = (double)tie->ai[i0]*(1.0-fr) +
			      (double)tie->ai[i1]*fr;
	    if ( wv<=0.0 ) continue;
	    xv.push_back( (double)res.mean_ai[base+k] );
	    yv.push_back( wv );
	}
	const int n = (int)xv.size();
	if ( n>=8 )
	{
	    double sx=0, sy=0, sxx=0, syy=0, sxy=0;
	    for ( int i=0; i<n; i++ )
	    {
		sx += xv[i]; sy += yv[i];
		sxx += xv[i]*xv[i]; syy += yv[i]*yv[i];
		sxy += xv[i]*yv[i];
	    }
	    const double vx = sxx-sx*sx/(double)n;
	    const double vy = syy-sy*sy/(double)n;
	    if ( vx>0.0 && vy>0.0 )
		wellCorr = (sxy-sx*sy/(double)n)/std::sqrt( vx*vy );
	    double mse = 0.0;
	    for ( int i=0; i<n; i++ )
	    {
		const double rel = (xv[i]-yv[i])/yv[i];
		mse += rel*rel;
	    }
	    wellRmse = std::sqrt( mse/(double)n )*100.0;
	    wellN = n;
	}
    }
    res.well_corr = wellCorr;
    res.well_rmse = wellRmse;
    res.well_n = wellN;

    res.syn_pct = nreal>0 ? sumSynPct/(double)nreal : 0.0;
    res.resid_pct = nreal>0 ? sumResPct/(double)nreal : 0.0;
    res.trace_corr = nreal>0 ? sumCorr/(double)nreal : 0.0;
    res.elapsed_s = tm.elapsed()/1000.0;
    res.ok = true;

    //---- 实验变差函数（垂向，井点样本）与模型对比 ---------------------
    QString varioLine;
    if ( krigOk && !obs.cols.empty() )
    {
	const int maxLag = std::min( nz-1, std::max( 4, (int)std::llround( 3.0*rz ) ) );
	QStringList parts;
	for ( int lag=1; lag<=maxLag; lag++ )
	{
	    double sum = 0.0;
	    int cnt = 0;
	    for ( const GsWellCol& col : obs.cols )
	    {
		for ( int q1=0; q1<col.obsCount; q1++ )
		{
		    const int i1 = col.obsStart + q1;
		    if ( i1<0 || i1>=nObsUse ) continue;
		    const int o1 = obsMap[(size_t)i1];
		    for ( int q2=q1+1; q2<col.obsCount; q2++ )
		    {
			const int i2 = col.obsStart + q2;
			if ( i2<0 || i2>=nObsUse ) continue;
			const int o2 = obsMap[(size_t)i2];
			if ( obs.k[(size_t)o2]-obs.k[(size_t)o1] != lag )
			    continue;
			const double dm = obs.m[(size_t)o2]-obs.m[(size_t)o1];
			sum += dm*dm;
			cnt++;
		    }
		}
	    }
	    if ( cnt<8 ) continue;
	    const double gExp = 0.5*sum/(double)cnt;
	    const double gMod = sigmaM*sigmaM*(1.0-nugF)*
		(1.0-gsCorr1D( lag, rz, expF ));
	    parts << QStringLiteral("lag %1 ms: 实验 %2 / 模型 %3")
		    .arg( (double)lag*dt*1000.0, 0, 'f', 1 )
		    .arg( gExp, 0, 'g', 4 )
		    .arg( gMod, 0, 'g', 4 );
	    if ( parts.size()>=5 ) break;
	}
	if ( !parts.isEmpty() )
	    varioLine = QStringLiteral("  实验变差函数（m²，井点对）：") +
			parts.join( QStringLiteral("；") ) + QStringLiteral("\n");
    }

    //---- 报告 ----------------------------------------------------------
    QString layerLine;
    for ( size_t li=0; li<spans.size(); li++ )
    {
	const GsLayerSpan& s = spans[li];
	const GsLayerPdf& lp = lpdf[li];
	layerLine += QStringLiteral(
	    "    层%1：目的层 %2~%3 ms，镶边 -%4/+%5 ms，砂体阈值 %6e6，"
	    "井点 %7（砂 %8 / 泥 %9）\n")
	    .arg( li+1 )
	    .arg( (double)grid.t0*1000.0 + s.kt0*dt*1000.0, 0, 'f', 1 )
	    .arg( (double)grid.t0*1000.0 + s.kt1*dt*1000.0, 0, 'f', 1 )
	    .arg( (double)( s.kt0-s.kp0 )*dt*1000.0, 0, 'f', 1 )
	    .arg( (double)( s.kp1-s.kt1 )*dt*1000.0, 0, 'f', 1 )
	    .arg( (double)lp.cutoff/1e6, 0, 'f', 3 )
	    .arg( lp.n ).arg( lp.phase[0].n ).arg( lp.phase[1].n );
    }
    QString rpt;
    rpt += QStringLiteral("地质统计学反演结果（StatMod MC 风格 · 线性高斯多实现 v2）\n");
    rpt += QStringLiteral("  算法：3D 可分离 Gaussian+Exponential+Nugget 变差函数先验；"
			  "逐道贝叶斯线性地震条件化（与 BLI 同 G/K/A 算子）；"
			  "井点简单克里金条件化；相控 PDF 与再条件化交替；"
			  "多实现统计与 Ranking\n");
    rpt += QStringLiteral("  变差函数：垂向变程 %1 ms（%2 样点），Inline 变程 %3 道，"
			  "Xline 变程 %4 道，指数占比 %5，块金占比 %6\n")
		.arg( (double)prm.vario.range_v_ms, 0, 'f', 1 )
		.arg( rz, 0, 'f', 2 )
		.arg( (double)prm.vario.range_inl_tr, 0, 'f', 1 )
		.arg( (double)prm.vario.range_crl_tr, 0, 'f', 1 )
		.arg( expF, 0, 'f', 2 )
		.arg( nugF, 0, 'f', 2 );
    if ( !varioLine.isEmpty() )
	rpt += varioLine;
    rpt += QStringLiteral("  先验/噪声：AI 标准差 %1（趋势均值 %2e6 → σ_m=%3），"
			  "噪声水平 %4%（地震 std %5 → σ_d %6）\n")
		.arg( (double)prm.ai_std, 0, 'f', 1 )
		.arg( trendMean/1e6, 0, 'f', 3 )
		.arg( sigmaM, 0, 'f', 5 )
		.arg( (double)prm.noise_pct, 0, 'f', 2 )
		.arg( seisStd, 0, 'f', 1 )
		.arg( sigmaD, 0, 'f', 1 );
    rpt += QStringLiteral("  PDF/相：井点样本 %1（目的层第一层），ln(AI/趋势) 均值 %2，"
			  "标准差 %3；相控 PDF（砂/泥）：%4（砂 %5 / 泥 %6）\n")
		.arg( res.pdf_n )
		.arg( (double)res.pdf_mean, 0, 'f', 4 )
		.arg( (double)res.pdf_std, 0, 'f', 4 )
		.arg( prm.multi_phase_pdf ? QStringLiteral("开")
					  : QStringLiteral("关") )
		.arg( res.sand_n ).arg( res.mud_n );
    rpt += QStringLiteral("  分层：%1 层；目的层样点 %2，镶边层样点 %3，网格 %4"
			  "（镶边层输出：%5）\n")
		.arg( res.n_layers ).arg( (qlonglong)nValid )
		.arg( (qlonglong)nPad ).arg( (qulonglong)total )
		.arg( prm.output_pads ? QStringLiteral("是") : QStringLiteral("否") );
    rpt += layerLine;
    rpt += QStringLiteral("  PDF 分位数映射：%1（交替 %2 次）；硬约束 AI：[%3, %4]e6\n")
		.arg( prm.use_pdf_transform ? QStringLiteral("开")
					    : QStringLiteral("关") )
		.arg( res.pdf_iters )
		.arg( prm.ai_min_limit>0.f ?
		      (double)prm.ai_min_limit/1e6 : -1.0, 0, 'f', 2 )
		.arg( prm.ai_max_limit>0.f ?
		      (double)prm.ai_max_limit/1e6 : -1.0, 0, 'f', 2 );
    if ( propOk )
	rpt += QStringLiteral("  云变换协模拟：属性 %1（井点 %2，AI→属性相关 %3，"
			      "分箱 %4，井点均值 %5，标准差 %6；"
			      "协模拟均值 %7，标准差 %8）\n")
		.arg( res.prop_name ).arg( res.prop_n )
		.arg( (double)res.prop_corr, 0, 'f', 3 )
		.arg( res.prop_bins )
		.arg( propAllMean, 0, 'g', 6 )
		.arg( propAllSd, 0, 'g', 6 )
		.arg( (double)res.prop_mean_all, 0, 'g', 6 )
		.arg( (double)res.prop_std_all, 0, 'g', 6 );
    else if ( wantProp )
	rpt += QStringLiteral("  云变换协模拟：井点属性样本不足（%1），未输出\n")
		.arg( propN );
    rpt += QStringLiteral("  实现数：%1（请求 %2，上限 32）；随机种子 %3；"
			  "井点条件化：%4（%5 井，观测 %6，正则 %7）\n")
		.arg( nreal ).arg( prm.n_realizations )
		.arg( (qulonglong)prm.seed )
		.arg( krigOk ? QStringLiteral("开") : QStringLiteral("关") )
		.arg( obs.namesUsed.isEmpty() ?
		      QStringLiteral("无") : obs.namesUsed.join(QStringLiteral(",")) )
		.arg( nObsUse ).arg( obsReg, 0, 'f', 2 );
    if ( mcOn )
	rpt += QStringLiteral("  非线性 MCMC：开；迭代 %1，每次建议 %2（总 %3），"
			      "接受 %4（率 %5%），相翻转 %6；"
			      "温度 %7→%8；平均能量（残差χ²/样点）%9→%10；"
			      "步长 %11σ_m，先验权重 %12，相先验权重 %13\n")
	    .arg( mcIters ).arg( mcNProp ).arg( mcProp )
	    .arg( mcAcc ).arg( res.mcmc_accept_rate*100.0, 0, 'f', 2 )
	    .arg( mcFlip )
	    .arg( mcT0, 0, 'f', 3 ).arg( mcT1, 0, 'f', 3 )
	    .arg( res.mcmc_energy0, 0, 'g', 6 )
	    .arg( res.mcmc_energy1, 0, 'g', 6 )
	    .arg( (double)prm.mcmc.step_scale, 0, 'f', 2 )
	    .arg( (double)prm.mcmc.prior_weight, 0, 'f', 2 )
	    .arg( (double)prm.mcmc.facies_weight, 0, 'f', 2 );
    else
	rpt += QStringLiteral("  非线性 MCMC：关（v2 线性高斯 + Gibbs 式交替）\n");
    rpt += QStringLiteral("  Ranking（按合成-地震逐道相关降序）：\n");
    const int nshow = std::min( nreal, 12 );
    for ( int q=0; q<nshow; q++ )
    {
	const int r = res.ranking[(size_t)q];
	rpt += QStringLiteral("    第%1名 实现#%2：逐道相关 %3，残差/地震 %4%，砂体比例 %5%\n")
		.arg( q+1 ).arg( r )
		.arg( (double)res.rank_scores[(size_t)r], 0, 'f', 4 )
		.arg( (double)res.rank_resid_pct[(size_t)r], 0, 'f', 2 )
		.arg( (double)res.rank_sand_frac[(size_t)r], 0, 'f', 2 );
    }
    rpt += QStringLiteral("    最佳实现：#%1（相关 %2，残差 %3%）；"
			  "多实现平均：合成/地震 %4%，残差/地震 %5%，逐道相关 %6\n")
		.arg( res.ranking.empty() ? 0 : res.ranking[0] )
		.arg( res.ranking.empty() ? 0.f :
		      res.rank_scores[(size_t)res.ranking[0]], 0, 'f', 4 )
		.arg( res.ranking.empty() ? 0.f :
		      res.rank_resid_pct[(size_t)res.ranking[0]], 0, 'f', 2 )
		.arg( res.syn_pct, 0, 'f', 2 )
		.arg( res.resid_pct, 0, 'f', 2 )
		.arg( res.trace_corr, 0, 'f', 4 );
    if ( statN>0 )
	rpt += QStringLiteral("  统计体（目的层 %1 样点）：平均 AI 均值 %2e6；"
			      "AI 标准差均值 %3e6；P10/P50/P90 均值 %4/%5/%6e6；"
			      "砂体概率均值 %7%\n")
		.arg( (qlonglong)statN )
		.arg( meanSum/(double)statN/1e6, 0, 'f', 3 )
		.arg( stdSum/(double)statN/1e6, 0, 'f', 3 )
		.arg( p10Sum/(double)statN/1e6, 0, 'f', 3 )
		.arg( p50Sum/(double)statN/1e6, 0, 'f', 3 )
		.arg( p90Sum/(double)statN/1e6, 0, 'f', 3 )
		.arg( (double)res.sand_prob_mean*100.0, 0, 'f', 2 );
    if ( wellN>=8 )
	rpt += QStringLiteral("  井点质控（平均 AI vs 测井，井 %1）：r=%2，相对 RMSE %3%，%4 样点\n")
		.arg( tie->name )
		.arg( wellCorr, 0, 'f', 4 )
		.arg( wellRmse, 0, 'f', 2 )
		.arg( wellN );
    else
	rpt += QStringLiteral("  井点质控：未提供标定井或有效样点不足\n");
    rpt += QStringLiteral("  网格：inline %1..%2 step %3 (%4)，xline %5..%6 step %7 (%8)，"
			  "z %9 样点 dt=%10 ms，共 %11 道\n")
		.arg( grid.inl0 ).arg( grid.inl1 ).arg( grid.inlstep ).arg( ninl )
		.arg( grid.crl0 ).arg( grid.crl1 ).arg( grid.crlstep ).arg( ncrl )
		.arg( nz ).arg( grid.dt*1000.f, 0, 'f', 2 )
		.arg( ninl*ncrl );
    rpt += QStringLiteral("  耗时：%1 s\n").arg( res.elapsed_s, 0, 'f', 2 );
    report = rpt;
    return true;
}


bool GeoDevInv::runInversion( const QString& seikey, const Grid3D& grid,
			      const std::vector<float>& wavelet,
			      int wavelet_shift,
			      float noise_factor, int niter,
			      const LowFreqModel& lf,
			      const WellProfile* tie,
			      InversionResult& res, QString& report,
			      const std::function<void(int,int)>& progress )
{
    res = InversionResult();
    res.grid = grid;
    if ( grid.ninl()<1 || grid.ncrl()<1 || grid.nz<2 )
    {
	report = QStringLiteral("反演：网格无效");
	return false;
    }
    if ( wavelet.empty() )
    {
	report = QStringLiteral("反演：缺少子波（请先做井震标定与子波提取）");
	return false;
    }
    if ( !lf.ok || lf.ln_ai.size()!=grid.total() ||
	 lf.vpvs.size()!=grid.total() )
    {
	report = QStringLiteral("反演：低频模型缺失或与网格尺寸不一致");
	return false;
    }
    if ( lf.grid.ninl()!=grid.ninl() || lf.grid.ncrl()!=grid.ncrl() ||
	 lf.grid.nz!=grid.nz || lf.grid.inl0!=grid.inl0 ||
	 lf.grid.crl0!=grid.crl0 )
    {
	report = QStringLiteral("反演：低频模型网格与反演网格不一致");
	return false;
    }

    MultiID mid;
    if ( !parseMid(seikey, mid) )
    {
	report = QStringLiteral("反演：无效地震体标识");
	return false;
    }
    PtrMan<IOObj> ioobj = IOM().get( mid );
    if ( !ioobj )
    {
	report = QStringLiteral("反演：工区数据库中找不到地震体");
	return false;
    }
    QString err;
    if ( !verifyTimeVolume(*ioobj, err) )
    {
	report = QStringLiteral("反演：%1").arg( err );
	return false;
    }

    QElapsedTimer tm;
    tm.start();

    WaveletOp op;
    op.init( grid.nz, wavelet, wavelet_shift );
    if ( op.norm2<=0.f )
    {
	report = QStringLiteral("反演：子波无效（能量为零）");
	return false;
    }

    const int ninl = grid.ninl();
    const int ncrl = grid.ncrl();
    const int nz = grid.nz;
    const size_t total = grid.total();
    res.ai.assign( total, 0.f );
    res.vpvs.assign( total, 1.73f );
    std::vector<unsigned char> done( total, 0 );

    const bool fista = niter>0;
    res.alg = fista
	? QStringLiteral("FISTA 稀疏脉冲 (L1 + soft-threshold, %1 次迭代)").arg(niter)
	: QStringLiteral("频域 Wiener 正则化 (noise_factor=%1)")
		.arg( noise_factor, 0, 'f', 3 );

    std::vector<std::complex<float>> buf;
    std::vector<float> ftmp, grad, ybuf, xnew, bt, d, r, aiTrace;
    int nprocessed = 0;

    SeisTrcReader rdr( mid, Seis::Vol );
    rdr.forceFloatData();
    if ( !rdr.prepareWork() )
    {
	report = QStringLiteral("反演：无法打开地震体读取器");
	return false;
    }

    double sumAi = 0.0;
    int nAi = 0;
    float aiMin = 1e30f, aiMax = -1e30f;
    float rMin = 1e30f, rMax = -1e30f;

    SeisTrc trc;
    while ( rdr.get(trc) )
    {
	const BinID bid = trc.info().binID();
	const int di = bid.inl() - grid.inl0;
	const int dc = bid.crl() - grid.crl0;
	if ( di<0 || dc<0 )
	    continue;
	if ( di%grid.inlstep!=0 || dc%grid.crlstep!=0 )
	    continue;
	const int il = di/grid.inlstep;
	const int ic = dc/grid.crlstep;
	if ( il>=ninl || ic>=ncrl )
	    continue;
	const size_t base = (size_t)( il*ncrl + ic )*(size_t)nz;

	//---- 取地震道并重采样到网格 z --------------------------------
	const double st = trc.info().sampling_.start_;
	const double sdt = trc.info().sampling_.step_;
	d.resize( nz );
	for ( int k=0; k<nz; k++ )
	{
	    const double t = (double)grid.t0 + (double)k*(double)grid.dt;
	    d[k] = sampleTrcAt( trc, t, st, sdt );
	}

	//---- 逐道反演 -------------------------------------------------
	if ( fista )
	    invertTraceFISTA( op, d, noise_factor, niter, r,
			      buf, ftmp, grad, ybuf, xnew, bt );
	else
	    invertTraceWiener( op, d, noise_factor, r, buf );

	// 反射系数去均值，避免积分漂移（低频趋势由背景模型提供）
	double rmean = 0.0;
	for ( float v : r ) rmean += v;
	rmean /= (double)nz;

	aiTrace.resize( nz );
	double cum = 0.0;
	for ( int k=0; k<nz; k++ )
	{
	    if ( k>0 )
		cum += 2.0*((double)r[k-1] - rmean);
	    const double lfai = std::exp( (double)lf.ln_ai[base+k] );
	    double a = lfai * std::exp( clampD( cum, -0.8, 0.8 ) );
	    a = clampD( a, lfai*0.45, lfai*2.0 );
	    const float af = (float)a;
	    res.ai[base+k] = af;
	    const float rr = lf.vpvs[base+k];
	    res.vpvs[base+k] = rr;
	    done[base+k] = 1;
	    aiMin = std::min( aiMin, af );
	    aiMax = std::max( aiMax, af );
	    rMin = std::min( rMin, rr );
	    rMax = std::max( rMax, rr );
	    sumAi += (double)af;
	    nAi++;
	}
	nprocessed++;
	if ( progress && (nprocessed%8)==0 )
	    progress( nprocessed, (int)grid.ntr() );
    }

    if ( nprocessed<1 )
    {
	report = QStringLiteral("反演：读取到 0 道（地震体与网格范围不重叠）");
	return false;
    }
    // 未读到/缺失道用低频模型补齐
    size_t nmissing = 0;
    for ( size_t idx=0; idx<total; idx++ )
    {
	if ( done[idx] ) continue;
	res.ai[idx] = (float)std::exp( (double)lf.ln_ai[idx] );
	res.vpvs[idx] = lf.vpvs[idx];
	nmissing++;
    }

    res.ok = true;
    res.ai_min = aiMin;
    res.ai_max = aiMax;
    res.ai_mean = nAi>0 ? (float)(sumAi/(double)nAi) : 0.f;
    res.ratio_min = rMin;
    res.ratio_max = rMax;
    res.elapsed_s = tm.elapsed()/1000.0;

    //---- 井点质控：在井旁位置独立反演一道并与测井 AI 对比 ----------
    double wellCorr = 0.0, wellRmse = 0.0;
    int wellN = 0;
    QString qcStr = QStringLiteral("  （未提供标定井，跳过）");
    if ( tie && tie->ok && !tie->seis.empty() )
    {
	// 用井点所在（或最近）网格位置的背景低频模型
	int bil = (int)std::llround( (double)(tie->inl - grid.inl0) /
				     (double)grid.inlstep );
	int bic = (int)std::llround( (double)(tie->crl - grid.crl0) /
				     (double)grid.crlstep );
	bil = std::max( 0, std::min( ninl-1, bil ) );
	bic = std::max( 0, std::min( ncrl-1, bic ) );
	const size_t base = (size_t)( bil*ncrl + bic )*(size_t)nz;

	const int tnz = (int)tie->time.size();
	const double tTie0 = tnz>0 ? (double)tie->time[0] : 0.0;
	const double tTieDt = (double)tie->dt;
	std::vector<float> dw( nz, 0.f );
	std::vector<unsigned char> inRg( nz, 0 );
	int nrg = 0;
	for ( int k=0; k<nz; k++ )
	{
	    if ( tnz<2 || tTieDt<=0.0 )
		break;
	    const double t = (double)grid.t0 + (double)k*(double)grid.dt;
	    const double pos = (t - tTie0)/tTieDt;
	    if ( pos<0.0 || pos>(double)(tnz-1) )
		continue;
	    inRg[k] = 1;
	    nrg++;
	    const int i0 = std::min( tnz-1, (int)std::floor(pos) );
	    const int i1 = std::min( tnz-1, i0+1 );
	    const double f = pos - (double)i0;
	    dw[k] = (float)( (double)tie->seis[i0]*(1.0-f) +
			     (double)tie->seis[i1]*f );
	}
	if ( nrg>=8 )
	{
	    std::vector<float> rw;
	    if ( fista )
		invertTraceFISTA( op, dw, noise_factor, niter, rw,
				  buf, ftmp, grad, ybuf, xnew, bt );
	    else
		invertTraceWiener( op, dw, noise_factor, rw, buf );
	    double rmean = 0.0;
	    for ( float v : rw ) rmean += v;
	    rmean /= (double)nz;

	    std::vector<double> x, yv;
	    x.reserve( nrg );
	    yv.reserve( nrg );
	    double cum = 0.0;
	    for ( int k=0; k<nz; k++ )
	    {
		if ( k>0 )
		    cum += 2.0*((double)rw[k-1] - rmean);
		if ( !inRg[k] )
		    continue;
		const double t = (double)grid.t0 + (double)k*(double)grid.dt;
		const double pos = (t - tTie0)/tTieDt;
		if ( pos<0.0 || pos>(double)(tnz-1) )
		    continue;
		const int i0 = std::min( tnz-1, (int)std::floor(pos) );
		const int i1 = std::min( tnz-1, i0+1 );
		const double f = pos - (double)i0;
		const double wv = (double)tie->ai[i0]*(1.0-f) +
				  (double)tie->ai[i1]*f;
		if ( wv<=0.0 )
		    continue;
		const double lfai = std::exp( (double)lf.ln_ai[base+k] );
		double a = lfai*std::exp( clampD(cum,-0.8,0.8) );
		a = clampD( a, lfai*0.45, lfai*2.0 );
		x.push_back( a );
		yv.push_back( wv );
	    }
	    const int n = (int)x.size();
	    if ( n>=8 )
	    {
		double sx=0, sy=0, sxx=0, syy=0, sxy=0;
		for ( int i=0; i<n; i++ )
		{
		    sx += x[i]; sy += yv[i];
		    sxx += x[i]*x[i]; syy += yv[i]*yv[i];
		    sxy += x[i]*yv[i];
		}
		const double vx = sxx - sx*sx/(double)n;
		const double vy = syy - sy*sy/(double)n;
		if ( vx>0.0 && vy>0.0 )
		    wellCorr = (sxy - sx*sy/(double)n)/std::sqrt(vx*vy);
		double mse = 0.0;
		for ( int i=0; i<n; i++ )
		{
		    const double rel = (x[i]-yv[i])/yv[i];
		    mse += rel*rel;
		}
		wellRmse = std::sqrt( mse/(double)n )*100.0;
		wellN = n;
		qcStr = QStringLiteral("  井点质控：井位 (%1,%2) 独立反演一道，"
				       "与测井 AI 相关系数 %3，相对 RMSE %4%，"
				       "%5 样点")
			.arg( tie->inl ).arg( tie->crl )
			.arg( wellCorr, 0, 'f', 4 )
			.arg( wellRmse, 0, 'f', 2 ).arg( n );
	    }
	}
    }
    res.well_corr = wellCorr;
    res.well_rmse = wellRmse;
    res.well_n = wellN;

    QString rpt;
    rpt += QStringLiteral("叠后反演结果\n");
    rpt += QStringLiteral("  算法：%1\n").arg( res.alg );
    rpt += QStringLiteral("  参数：subwave=%1 点，子波时移 %2 样点，"
			  "noise_factor=%3，niter=%4\n")
		.arg( wavelet.size() ).arg( wavelet_shift )
		.arg( noise_factor, 0, 'f', 3 )
		.arg( niter );
    rpt += QStringLiteral("  网格：inline %1..%2 step %3 (%4)，"
			  "xline %5..%6 step %7 (%8)，z %9 样点 dt=%10 ms，"
			  "共 %11 道\n")
		.arg( grid.inl0 ).arg( grid.inl1 ).arg( grid.inlstep ).arg( ninl )
		.arg( grid.crl0 ).arg( grid.crl1 ).arg( grid.crlstep ).arg( ncrl )
		.arg( nz ).arg( grid.dt*1000.f, 0, 'f', 2 )
		.arg( grid.ntr() );
    rpt += QStringLiteral("  处理道数：%1（缺失道用低频补 %2）\n")
		.arg( nprocessed ).arg( nmissing );
    rpt += QStringLiteral("  P 波阻抗 AI：min %1e6，max %2e6，mean %3e6\n")
		.arg( aiMin/1e6, 0, 'f', 3 )
		.arg( aiMax/1e6, 0, 'f', 3 )
		.arg( res.ai_mean/1e6, 0, 'f', 3 );
    rpt += QStringLiteral("  Vp/Vs 比值：min %1，max %2\n")
		.arg( rMin, 0, 'f', 3 ).arg( rMax, 0, 'f', 3 );
    rpt += qcStr + QStringLiteral("\n");
    rpt += QStringLiteral("  耗时：%1 s\n").arg( res.elapsed_s, 0, 'f', 2 );
    report = rpt;
    return true;
}


bool GeoDevInv::writeVolume( const QString& name, const Grid3D& grid,
			     const std::vector<float>& data, const char* type,
			     QString& key, QString& err )
{
    key.clear();
    if ( grid.ninl()<1 || grid.ncrl()<1 || grid.nz<1 )
    {
	err = QStringLiteral("写体：网格无效");
	return false;
    }
    if ( data.size()!=grid.total() )
    {
	err = QStringLiteral("写体：数据长度与网格不一致");
	return false;
    }
    if ( name.trimmed().isEmpty() )
    {
	err = QStringLiteral("写体：数据集名称为空");
	return false;
    }
    BufferString bsn( name.toUtf8().constData() );

    IOObjContext ctxt( mIOObjContext(SeisTrc) );
    ctxt.forread_ = false;
    ctxt.deftransl_ = CBVSSeisTrcTranslator::translKey();
    CtxtIOObj ctio( ctxt );
    ctio.setName( bsn.buf() );
    IOM().getNewEntry( ctio );
    if ( !ctio.ioobj_ )
    {
	err = QStringLiteral("无法在当前工区数据库中新建 CBVS 数据集条目");
	return false;
    }
    IOObj* ioobj = ctio.ioobj_;
    ctio.ioobj_ = nullptr;

    ZDomain::setTime( ioobj->pars() );
    ioobj->pars().set( "GeoDevKit.Source", "GeoDevKit seismic inversion" );
    ioobj->pars().set( "GeoDevKit.Type", type ? type : "AI" );
    ioobj->updateCreationPars();
    if ( !IOM().commitChanges(*ioobj) )
    {
	err = QStringLiteral("无法把新数据集条目提交到工区数据库");
	delete ioobj;
	return false;
    }
    const MultiID mid = ioobj->key();
    PtrMan<IOObj> keep( ioobj );

    const Seis::GeomType gt = Seis::Vol;
    SeisTrcWriter wrr( *ioobj, &gt );
    SeisTrc trc( grid.nz );
    trc.info().sampling_ = SamplingData<float>( grid.t0, grid.dt );
    const int ninl = grid.ninl();
    const int ncrl = grid.ncrl();
    int seq = 0;
    for ( int il=0; il<ninl; il++ )
    {
	const int inl = grid.inl0 + il*grid.inlstep;
	for ( int ic=0; ic<ncrl; ic++ )
	{
	    const int crl = grid.crl0 + ic*grid.crlstep;
	    trc.zero();
	    const float* src = &data[ (size_t)( il*ncrl + ic )*(size_t)grid.nz ];
	    for ( int k=0; k<grid.nz; k++ )
		trc.set( k, src[k], 0 );
	    trc.info().setPos( BinID(inl,crl) ).calcCoord();
	    trc.info().refnr_ = (float)(ic+1);
	    trc.info().seqnr_ = ++seq;
	    if ( !wrr.put(trc) )
	    {
		err = QStringLiteral("SeisTrcWriter::put 失败（inline=%1, xline=%2）")
			.arg( inl ).arg( crl );
		wrr.close();
		return false;
	    }
	}
    }
    if ( !wrr.close() )
    {
	err = QStringLiteral("SeisTrcWriter::close 失败");
	return false;
    }
    wrr.finish();
    IOM().commitChanges( *ioobj );
    key = QString::fromUtf8( mid.toString().buf() );

    // 读回校验：确认 OpendTect 自己的读取器可以打开并读到数据
    {
	SeisTrcReader rdr( mid, Seis::Vol );
	rdr.forceFloatData();
	if ( !rdr.prepareWork() )
	{
	    err = QStringLiteral("写体后读回校验失败：读取器无法打开");
	    return false;
	}
	SeisTrc chk;
	int cnt = 0;
	while ( rdr.get(chk) )
	{
	    cnt++;
	    if ( cnt==1 && chk.size()!=grid.nz )
	    {
		err = QStringLiteral("写体后读回校验失败：样点数 %1 != %2")
			.arg( chk.size() ).arg( grid.nz );
		return false;
	    }
	}
	if ( cnt<ninl*ncrl )
	{
	    err = QStringLiteral("写体后读回校验失败：读到 %1 道 < %2")
			.arg( cnt ).arg( ninl*ncrl );
	    return false;
	}
    }
    return true;
}


bool GeoDevInv::writeF32( const QString& fn, const std::vector<float>& data,
			  QString& err )
{
    QFile f( fn );
    if ( !f.open(QIODevice::WriteOnly) )
    {
	err = QStringLiteral("无法写入文件：%1").arg( fn );
	return false;
    }
    if ( !data.empty() )
    {
	const qint64 nbytes = (qint64)data.size()*sizeof(float);
	if ( f.write( (const char*)data.data(), nbytes )!=nbytes )
	{
	    err = QStringLiteral("写入文件不完整：%1").arg( fn );
	    return false;
	}
    }
    f.close();
    return true;
}


/*---------------- 外部数据快速导入（Jason 实例验收） -------------------*/

namespace
{

struct JasonTrackPt
{ double md = 0, x = 0, y = 0, z = 0; };

struct JasonWellTxt
{
    QString name;
    double x = 0, y = 0, td = 0;
    std::vector<JasonTrackPt> track;
    std::vector<std::pair<float,float>> d2t;
    std::vector<std::pair<QString,std::vector<std::pair<float,float>>>> logs;
};

static bool readJasonWellTxt( const QString& fn, JasonWellTxt& out )
{
    out = JasonWellTxt();
    QFile f( fn );
    if ( !f.open(QIODevice::ReadOnly) )
	return false;
    const QStringList lines = QString::fromUtf8(f.readAll()).split('\n');
    f.close();
    enum { Hdr, Trk, D2T, Log } mode = Hdr;
    for ( const QString& rawline : lines )
    {
	const QString line = rawline.trimmed();
	if ( line.isEmpty() )
	    continue;
	if ( line.startsWith("NAME ") )
	{ out.name = line.mid(5).trimmed(); continue; }
	if ( line.startsWith("X ") )
	{ out.x = line.mid(2).toDouble(); continue; }
	if ( line.startsWith("Y ") )
	{ out.y = line.mid(2).toDouble(); continue; }
	if ( line.startsWith("TD ") )
	{ out.td = line.mid(3).toDouble(); continue; }
	if ( line=="TRACK" ) { mode = Trk; continue; }
	if ( line=="D2T" ) { mode = D2T; continue; }
	if ( line.startsWith("LOG ") )
	{
	    out.logs.emplace_back( line.mid(4).trimmed(),
				   std::vector<std::pair<float,float>>() );
	    mode = Log;
	    continue;
	}
	const QStringList tk = line.split( QRegularExpression("\\s+"),
					   Qt::SkipEmptyParts );
	if ( mode==Trk && tk.size()>=4 )
	{
	    JasonTrackPt pt;
	    pt.md = tk[0].toDouble(); pt.x = tk[1].toDouble();
	    pt.y = tk[2].toDouble(); pt.z = tk[3].toDouble();
	    out.track.push_back( pt );
	}
	else if ( mode==D2T && tk.size()>=2 )
	    out.d2t.push_back( { (float)tk[0].toDouble(),
				 (float)tk[1].toDouble() } );
	else if ( mode==Log && tk.size()>=2 && !out.logs.empty() )
	    out.logs.back().second.push_back( { (float)tk[0].toDouble(),
					       (float)tk[1].toDouble() } );
    }
    return !out.name.isEmpty() && !out.track.empty() &&
	   !out.d2t.empty() && !out.logs.empty();
}

} // anonymous namespace


bool GeoDevInv::importJasonSeismic( const QString& dir, const QString& cubename,
				    QString& report )
{
    report.clear();
    const QString rawfn = QDir(dir).filePath( QStringLiteral("seis.f32") );
    const QString metafn = QDir(dir).filePath( QStringLiteral("seis_meta.json") );
    QFile mf( metafn );
    if ( !mf.open(QIODevice::ReadOnly) )
    {
	report = QStringLiteral("无法读取元数据 %1").arg( metafn );
	return false;
    }
    const QString js = QString::fromUtf8( mf.readAll() );
    mf.close();
    auto intv = [&js]( const char* key, int defv ) -> int
    {
	const QRegularExpression re( QStringLiteral("\"%1\"\\s*:\\s*(-?\\d+)")
				     .arg(QString::fromLatin1(key)) );
	const auto m = re.match( js );
	return m.hasMatch() ? m.captured(1).toInt() : defv;
    };
    auto dblv = [&js]( const char* key, double defv ) -> double
    {
	const QRegularExpression re( QStringLiteral("\"%1\"\\s*:\\s*(-?[0-9.eE+]+)")
				     .arg(QString::fromLatin1(key)) );
	const auto m = re.match( js );
	return m.hasMatch() ? m.captured(1).toDouble() : defv;
    };
    Grid3D grid;
    grid.nz = intv( "ns", 501 );
    grid.t0 = (float)dblv( "t0", 1.2 );
    grid.dt = (float)dblv( "dt", 0.004 );
    const int ninl = intv( "ninl", 220 );
    const int ncrl = intv( "ncrl", 370 );
    grid.inl0 = intv( "inl0", 1 );
    grid.crl0 = intv( "crl0", 1 );
    grid.inlstep = 1;
    grid.crlstep = 1;
    grid.inl1 = grid.inl0 + (ninl-1);
    grid.crl1 = grid.crl0 + (ncrl-1);
    if ( grid.ninl()<1 || grid.ncrl()<1 || grid.nz<1 )
    {
	report = QStringLiteral("元数据网格无效");
	return false;
    }

    QFile rf( rawfn );
    if ( !rf.open(QIODevice::ReadOnly) )
    {
	report = QStringLiteral("无法读取地震数据 %1").arg( rawfn );
	return false;
    }
    const qint64 need = (qint64)grid.total()*sizeof(float);
    if ( rf.size()!=need )
    {
	report = QStringLiteral("seis.f32 大小 %1 与网格所需 %2 字节不一致")
			.arg( rf.size() ).arg( need );
	return false;
    }
    std::vector<float> data( grid.total() );
    if ( rf.read( (char*)data.data(), need )!=need )
    {
	report = QStringLiteral("seis.f32 读取不完整");
	return false;
    }
    rf.close();

    QString key, err;
    if ( !writeVolume( cubename, grid, data,
		       "Imported seismic (SEG-Y -> CBVS via GeoDevKit)",
		       key, err ) )
    {
	report = QStringLiteral("写入 CBVS 失败：%1").arg( err );
	return false;
    }
    double sum2 = 0., mx = 0.;
    size_t nfin = 0;
    for ( float v : data )
    {
	if ( std::isfinite(v) )
	{
	    sum2 += (double)v*v;
	    mx = std::max( mx, (double)std::fabs(v) );
	    nfin++;
	}
    }
    report += QStringLiteral("  地震体：%1（%2）\n")
		.arg( cubename ).arg( key );
    report += QStringLiteral("  几何：%1 道 × %2 样点，inline %3～%4，crossline %5～%6\n")
		.arg( grid.ntr() ).arg( grid.nz )
		.arg( grid.inl0 ).arg( grid.inl1 )
		.arg( grid.crl0 ).arg( grid.crl1 );
    report += QStringLiteral("  时间：%1～%2 s，dt %3 s；RMS %4，峰值 %5；有效样点 %6/%7\n")
		.arg( grid.t0, 0, 'f', 3 )
		.arg( grid.t0 + (grid.nz-1)*grid.dt, 0, 'f', 3 )
		.arg( grid.dt, 0, 'f', 3 )
		.arg( nfin ? std::sqrt(sum2/(double)nfin) : 0.0, 0, 'f', 2 )
		.arg( mx, 0, 'f', 1 ).arg( nfin ).arg( data.size() );
    return true;
}


bool GeoDevInv::importJasonWells( const QString& dir, QString& report )
{
    report.clear();
    const QDir d( dir );
    const QStringList files = d.entryList( QStringList() << "well_*.txt",
					   QDir::Files, QDir::Name );
    if ( files.isEmpty() )
    {
	report = QStringLiteral("目录 %1 下没有 well_*.txt").arg( dir );
	return false;
    }
    int nok = 0;
    for ( const QString& fnm : files )
    {
	const QString full = d.filePath( fnm );
	JasonWellTxt w;
	if ( !readJasonWellTxt( full, w ) )
	{
	    report += QStringLiteral("  %1：解析失败或内容不完整\n").arg( fnm );
	    continue;
	}
	const QByteArray nm8 = w.name.toUtf8();
	if ( PtrMan<IOObj> existing = Well::findIOObj( nm8.constData(), nullptr ) )
	{
	    nok++;
	    report += QStringLiteral("  井 %1：已存在，跳过\n").arg( w.name );
	    continue;
	}
	RefMan<Well::Data> wd = new Well::Data( nm8.constData() );
	wd->info().uwid_ = nm8.constData();
	wd->info().surfacecoord_ = Coord( w.x, w.y );
	wd->info().replvel_ = 2000.f;
	for ( const auto& pt : w.track )
	    wd->track().addPoint( Coord3(pt.x,pt.y,pt.z), (float)pt.md );

	auto* dm = new Well::D2TModel;
	for ( const auto& p : w.d2t )
	    dm->add( p.first, p.second );
	if ( !wd->setD2TModel( dm ) )
	{
	    report += QStringLiteral("  %1：设置时深模型失败\n").arg( w.name );
	    continue;
	}
	for ( const auto& lp : w.logs )
	{
	    const QByteArray ln8 = lp.first.toUtf8();
	    auto* lg = new Well::Log( ln8.constData() );
	    lg->setMnemonicLabel( ln8.constData() );
	    for ( const auto& s : lp.second )
		lg->addValue( s.first, s.second );
	    wd->logs().add( lg );
	}

	PtrMan<CtxtIOObj> ctio = mMkCtxtIOObj( Well );
	ctio->setName( nm8.constData() );
	ctio->fillObj();
	if ( !ctio->ioobj_ )
	{
	    report += QStringLiteral("  %1：无法创建井数据库条目\n").arg( w.name );
	    continue;
	}
	IOObj* rawobj = ctio->ioobj_;
	ctio->ioobj_ = nullptr;
	PtrMan<IOObj> ioobj( rawobj );

	Well::Writer ww( *ioobj, *wd );
	const bool wrote = ww.put();
	IOM().commitChanges( *ioobj );
	if ( !wrote )
	{
	    report += QStringLiteral("  %1：写井失败 %2\n")
		.arg( w.name )
		.arg( QString::fromLocal8Bit( ww.errMsg().getString().buf() ) );
	    continue;
	}
	nok++;
	report += QStringLiteral("  井 %1：坐标 (%2, %3)，轨迹 %4 点，时深 %5 点，"
				 "曲线 %6 条（")
		.arg( w.name )
		.arg( w.x, 0, 'f', 2 ).arg( w.y, 0, 'f', 2 )
		.arg( w.track.size() ).arg( w.d2t.size() ).arg( w.logs.size() );
	for ( size_t i=0; i<w.logs.size(); i++ )
	    report += QStringLiteral("%1%2(%3 点)")
		.arg( i ? ", " : "" ).arg( w.logs[i].first )
		.arg( w.logs[i].second.size() );
	report += QStringLiteral(")；%1\n")
		.arg( QString::fromLatin1( ioobj->key().toString().buf() ) );
    }
    if ( nok<1 )
    {
	report = QStringLiteral("没有成功导入任何井\n") + report;
	return false;
    }
    report = QStringLiteral("成功导入 %1 / %2 口井：\n").arg( nok ).arg( files.size() )
	     + report;
    return true;
}
