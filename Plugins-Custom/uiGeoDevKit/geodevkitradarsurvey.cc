/*+
________________________________________________________________________

 矿井地质雷达 (*.dat) -> OpendTect 工区数据集（CBVS）直写器 —— 实现

 关键 API（v8.1.0）：
   IOM().getNewEntry(CtxtIOObj&)  新建条目并立即写 <survey>/Seismics/.omf
   ZDomain::setDepth/SetSI(pars) 标注 Z 域
   SeisTrcWriter(IOObj&, &Seis::Vol) + put(SeisTrc)
   close() / finish() / IOM().commitChanges()  收尾并通知 GUI
   SeisTrcReader 读回验证：证明 OpendTect 自己的读取器能加载该数据集
________________________________________________________________________
-*/

#include "geodevkitradarsurvey.h"

#include "geodevkitradar.h"
#include "uigeodevkitmod.h"

#include "binid.h"
#include "ctxtioobj.h"
#include "ioman.h"
#include "ioobj.h"
#include "multiid.h"
#include "ptrman.h"
#include "samplingdata.h"
#include "seiscbvs.h"
#include "seisread.h"
#include "seiswrite.h"
#include "seistrc.h"
#include "survinfo.h"
#include "uistring.h"
#include "zdomain.h"

#include <algorithm>
#include <cmath>
#include <vector>


static IOObj* createVolumeObj( const char* nm, int zmode,
			       const char* sourceinfo, BufferString& errmsg )
{
    IOObjContext ctxt( mIOObjContext(SeisTrc) );
    ctxt.forread_ = false;
    ctxt.deftransl_ = CBVSSeisTrcTranslator::translKey();  // "CBVS"

    CtxtIOObj ctio( ctxt );
    ctio.setName( nm );
    // getNewEntry 强制新建而不是复用同名条目，避免覆盖用户已有数据集。
    IOM().getNewEntry( ctio );
    if ( !ctio.ioobj_ )
    {
	errmsg = "Cannot create output CBVS volume entry in the survey database";
	return nullptr;
    }

    // CtxtIOObj 的析构为空（见 ctxtioobj.cc），所有权在此转移。
    IOObj* ioobj = ctio.ioobj_;
    ctio.ioobj_ = nullptr;

    if ( zmode==0 )
	ZDomain::setDepth( ioobj->pars() );
    else
	ZDomain::setSI( ioobj->pars() );

    // 把来源与换算参数写进条目，便于日后在 OpendTect 里追溯。
    ioobj->pars().set( "GeoDevKit.Source", sourceinfo );
    ioobj->pars().set( "GeoDevKit.Type", "Mine GPR B-scan" );
    ioobj->updateCreationPars();
    if ( !IOM().commitChanges(*ioobj) )
    {
	errmsg = "Cannot commit new volume entry to the survey database";
	delete ioobj;
	return nullptr;
    }
    return ioobj;
}


static std::string uiStr( const uiString& s )
{
    return std::string( s.getString().buf() );
}


bool GeoDevRadarSurveyWriter::verify( const char* keystr,
			GeoDevRadarVolumeResult& res, std::string& errmsg )
{
    MultiID mid;
    if ( !mid.fromString(keystr) )
    { errmsg = "Invalid MultiID for verification"; return false; }

    PtrMan<IOObj> ioobj = IOM().get( mid );
    if ( !ioobj )
    { errmsg = "Dataset entry not found in the survey database"; return false; }

    SeisTrcReader rdr( mid, Seis::Vol );
    rdr.forceFloatData();
    if ( !rdr.prepareWork() )
    { errmsg = "SeisTrcReader::prepareWork() failed"; return false; }

    SeisTrc trc;
    int cnt = 0;
    while ( rdr.get(trc) )
    {
	if ( cnt==0 )
	{
	    res.verify_ns = trc.size();
	    res.verify_zstart = trc.info().sampling_.start_;
	    res.verify_zstep = trc.info().sampling_.step_;
	    for ( int k=0; k<8; k++ )
		res.verify_first[k] = k<trc.size() ? trc.get(k,0) : 0.f;
	}
	cnt++;
    }

    res.verify_ntrcs = cnt;
    if ( cnt<1 )
    { errmsg = "OpendTect reader returned no traces"; return false; }
    return true;
}


bool GeoDevRadarSurveyWriter::write(
	const std::vector<std::string>& files,
	const std::vector<std::string>& labels,
	const GeoDevRadarVolumePar& par,
	GeoDevRadarVolumeResult& res,
	std::string& errmsg,
	ProgressCB cb )
{
    res = GeoDevRadarVolumeResult();
    if ( files.empty() )
    { errmsg = "No .dat files selected"; return false; }
    if ( labels.size()!=files.size() )
    { errmsg = "Internal: file/label count mismatch"; return false; }

    GeoDevRadarReader reader;

    //---- 第一遍：只读头，确定统一 Z 与网格范围 ------------------------
    std::vector<GeoDevRadarInfo> infos( files.size() );
    int nsc = 0, maxntr = 0;
    std::vector<double> dts;
    for ( size_t i=0; i<files.size(); i++ )
    {
	std::vector<float> dummy;
	if ( !reader.read(files[i].c_str(), infos[i], dummy) )
	{
	    errmsg = "Cannot parse " + files[i] + ": " + infos[i].errmsg;
	    return false;
	}
	nsc = std::max( nsc, infos[i].ns );
	maxntr = std::max( maxntr, infos[i].ntr );
	dts.push_back( infos[i].dt_ns );
    }

    const StepInterval<float> zrg = SI().zRange( false );
    const StepInterval<int> inlrg = SI().inlRange( false );
    const StepInterval<int> crlrg = SI().crlRange( false );
    const int inlstart = inlrg.start_;
    const int inlstep = inlrg.step_>0 ? inlrg.step_ : 1;
    const int crlstart = crlrg.start_;
    const int crlstep = crlrg.step_>0 ? crlrg.step_ : 1;
    res.inlstart = inlstart;
    res.inlstop = inlstart + (int)files.size()*inlstep;
    res.crlstart = crlstart;
    res.crlstop = crlstart + (maxntr-1)*crlstep;
    res.crloutside = res.crlstop > crlrg.stop_;

    // 合并体统一 Z：深度域取 dt 中位数换算，兼容模式铺满工区 Z 轴。
    double zstart = 0., zstep = 0.;
    if ( par.zmode==0 )
    {
	std::sort( dts.begin(), dts.end() );
	const double dtref = dts[dts.size()/2];
	zstep = par.velocity * dtref / 2.0;
    }
    else
    {
	zstart = zrg.start_;
	zstep = (zrg.stop_-zrg.start_) / std::max(1,nsc-1);
    }
    res.zstart = zstart;
    res.zstep = zstep;
    res.zstop = zstart + zstep*(nsc-1);
    res.ns = nsc;
    res.nrlines = (int)files.size();

    const Seis::GeomType gt = Seis::Vol;
    BufferString bserrmsg;
    const bool merged = (par.mode==0);

    //---- 合并为一个 3D 体 ------------------------------------------------
    if ( merged )
    {
	PtrMan<IOObj> ioobj( createVolumeObj(par.prefix.c_str(), par.zmode,
					    "merged .dat lines", bserrmsg) );
	if ( !ioobj ) { errmsg = bserrmsg.buf(); return false; }
	const MultiID mid = ioobj->key();

	SeisTrcWriter wrr( *ioobj, &gt );
	SeisTrc trc( nsc );
	trc.info().sampling_ = SamplingData<float>( (float)zstart, (float)zstep );
	int seq = 0;
	bool cancelled = false;
	for ( size_t i=0; i<files.size(); i++ )
	{
	    GeoDevRadarInfo& info = infos[i];
	    std::vector<float> data;
	    if ( !reader.read(files[i].c_str(), info, data) )
	    {
		errmsg = "Cannot read " + files[i];
		wrr.close(); return false;
	    }
	    const int inl = inlstart + (int)i*inlstep;
	    for ( int j=0; j<info.ntr; j++ )
	    {
		trc.zero();
		const float* src = &data[(size_t)j*info.ns];
		for ( int z=0; z<info.ns; z++ )
		    trc.set( z, src[z], 0 );
		trc.info().setPos( BinID(inl,crlstart+j*crlstep) ).calcCoord();
		trc.info().refnr_ = (float)(j+1);
		trc.info().seqnr_ = ++seq;
		if ( !wrr.put(trc) )
		{
		    errmsg = "SeisTrcWriter::put failed: " + uiStr(wrr.errMsg());
		    wrr.close(); return false;
		}
	    }
	    res.ntrcs += info.ntr;
	    if ( cb && !cb((int)i+1,(int)files.size(),
			   std::string("写入 ")+labels[i]) )
	    { cancelled = true; break; }
	}
	if ( !wrr.close() )
	{ errmsg = "SeisTrcWriter::close failed"; return false; }
	wrr.finish();
	IOM().commitChanges( *ioobj );

	res.names.push_back( std::string(ioobj->name().buf()) );
	res.keys.push_back( std::string(mid.toString().buf()) );
	res.sources.push_back( "全部 " + std::to_string(files.size()) + " 条测线" );
	res.trcspervol.push_back( res.ntrcs );

	errmsg = cancelled ? "Cancelled by user (partial volume written)" : "";
	return !cancelled;
    }

    //---- 每条测线一个独立数据集（各自真实 ns / dz，无需补零） ----------
    for ( size_t i=0; i<files.size(); i++ )
    {
	GeoDevRadarInfo& info = infos[i];
	double z0 = 0., dz = 0.;
	if ( par.zmode==0 )
	    dz = par.velocity * info.dt_ns / 2.0;
	else
	{
	    z0 = zrg.start_;
	    dz = (zrg.stop_-zrg.start_) / std::max(1,info.ns-1);
	}

	const std::string nm = par.prefix + "_" + labels[i];
	PtrMan<IOObj> ioobj( createVolumeObj(nm.c_str(), par.zmode,
					    files[i].c_str(), bserrmsg) );
	if ( !ioobj )
	{ errmsg = bserrmsg.buf(); return false; }
	const MultiID mid = ioobj->key();

	SeisTrcWriter wrr( *ioobj, &gt );
	SeisTrc trc( info.ns );
	trc.info().sampling_ = SamplingData<float>( (float)z0, (float)dz );
	std::vector<float> data;
	if ( !reader.read(files[i].c_str(), info, data) )
	{
	    errmsg = "Cannot read " + files[i];
	    wrr.close(); return false;
	}
	bool ok = true;
	for ( int j=0; j<info.ntr; j++ )
	{
	    const float* src = &data[(size_t)j*info.ns];
	    for ( int z=0; z<info.ns; z++ ) trc.set( z, src[z], 0 );
	    trc.info().setPos( BinID(inlstart,crlstart+j*crlstep) ).calcCoord();
	    trc.info().refnr_ = (float)(j+1);
	    trc.info().seqnr_ = j+1;
	    if ( !wrr.put(trc) )
	    {
		errmsg = "SeisTrcWriter::put failed: " + uiStr(wrr.errMsg());
		ok = false; break;
	    }
	}
	if ( !wrr.close() ) ok = false;
	wrr.finish();
	IOM().commitChanges( *ioobj );
	if ( !ok ) return false;

	res.names.push_back( std::string(ioobj->name().buf()) );
	res.keys.push_back( std::string(mid.toString().buf()) );
	res.sources.push_back( files[i] );
	res.trcspervol.push_back( info.ntr );
	res.ntrcs += info.ntr;

	if ( cb && !cb((int)i+1,(int)files.size(),
		       std::string("写入 ")+labels[i]) )
	{ errmsg = "Cancelled by user"; return false; }
    }

    res.ns = nsc;
    res.zstart = zstart;
    res.zstep = zstep;
    return true;
}
