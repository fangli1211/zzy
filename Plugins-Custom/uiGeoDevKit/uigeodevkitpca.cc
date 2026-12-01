/*+
________________________________________________________________________

 GeoDevKit — multi-volume PCA dimensionality-reduction wizard
________________________________________________________________________
-*/

#include "uigeodevkitpca.h"

#include "uigeodevkitmod.h"

#include "geodevkitpca.h"

#include "bufstringset.h"
#include "ioman.h"
#include "ioobj.h"
#include "od_ostream.h"
#include "oddirs.h"
#include "filepath.h"
#include "seisioobjinfo.h"
#include "seisread.h"
#include "seistrc.h"
#include "seistrctr.h"
#include "uibutton.h"
#include "uigeninput.h"
#include "uigroup.h"
#include "uiioobjsel.h"
#include "uilabel.h"
#include "uimsg.h"
#include "uitextedit.h"


uiGeoDevKitPCADlg::uiGeoDevKitPCADlg( uiParent* p )
    : uiDialog(p,uiDialog::Setup(tr("Multi-volume PCA ranking"),
	 tr("Rank component volumes by principal-component variance share"),
	 mNoHelpKey))
{
    uiIOObjSel* prev = nullptr;
    for ( int i=0; i<sMaxInputs; i++ )
    {
	BufferString lbl( "Component " ); lbl.add( i+1 );
	inp_[i] = new uiIOObjSel( this, mIOObjContext(SeisTrc), tr(lbl.buf()) );
	if ( prev ) inp_[i]->attach( alignedBelow, prev );
	prev = inp_[i];
    }
    // 前两个为必填提示，其余可选
    inp_[0]->setName( "PCA component 1" );
    inp_[1]->setName( "PCA component 2" );

    maxsamplesfld_ = new uiGenInput( this, tr("Max samples"),
				     IntInpSpec(20000) );
    maxsamplesfld_->attach( alignedBelow, prev );

    stridefld_ = new uiGenInput( this, tr("Trace stride"),
				 IntInpSpec(1) );
    stridefld_->attach( alignedBelow, maxsamplesfld_ );

    outfld_ = new uiGenInput( this, tr("Report file name"),
			      StringInpSpec("PCA_components.txt") );
    outfld_->attach( alignedBelow, stridefld_ );

    infolbl_ = new uiLabel( this, tr(
	"All input volumes must share the same geometry. Samples are taken "
	"evenly across traces up to the budget; variance shares rank the "
	"components without SVD.") );
    infolbl_->attach( alignedBelow, outfld_ );

    runbut_ = new uiPushButton( this, tr("&Run PCA"),
			mCB(this,uiGeoDevKitPCADlg,runCB), true );
    runbut_->attach( alignedBelow, infolbl_ );

    logfld_ = new uiTextEdit( this, "PCA run log", true );
    logfld_->setPrefHeightInChar( 10 );
    logfld_->attach( alignedBelow, runbut_ );
}


uiGeoDevKitPCADlg::~uiGeoDevKitPCADlg()
{
}

// TypeSet<T*> 无 deepErase 重载，显式逐个释放
template <class T> static void deletePtrSet( TypeSet<T*>& set )
{
    for ( int i=0; i<set.size(); i++ ) delete set[i];
    set.erase();
}


void uiGeoDevKitPCADlg::log( const uiString& msg )
{
    BufferString txt = logfld_->text();
    txt.add( msg.getFullString() ).add( "\n" );
    logfld_->setText( txt.buf() );
}


void uiGeoDevKitPCADlg::runCB( CallBacker* )
{
    TypeSet<MultiID> mids;
    BufferStringSet nms;
    for ( int i=0; i<sMaxInputs; i++ )
    {
	const MultiID mid = inp_[i]->key();
	if ( mid.isUdf() ) continue;
	PtrMan<IOObj> ioobj = IOM().get( mid );
	if ( !ioobj ) continue;
	SeisIOObjInfo sii( *ioobj );
	if ( !sii.isOK() || sii.is2D() )
	{
	    uiMSG().error( tr("Component %1 is not a 3D volume.").arg(i+1) );
	    return;
	}
	mids += mid;
	nms.add( ioobj->name() );
    }
    if ( mids.size()<2 )
    {
	uiMSG().error( tr("Select at least two component volumes.") );
	return;
    }

    const int maxsamples = maxsamplesfld_->getIntValue();
    const int stride = stridefld_->getIntValue();
    if ( maxsamples<100 || stride<1 )
    {
	uiMSG().error( tr("Max samples must be >=100 and stride >=1.") );
	return;
    }

    GeoDevPCA pca( mids.size(), maxsamples );
    TypeSet<SeisTrcReader*> readers;
    bool allocerr = false;
    for ( int i=0; i<mids.size(); i++ )
    {
	SeisTrcReader* rdr = new SeisTrcReader( mids[i], Seis::Vol );
	if ( !rdr->prepareWork() )
	{
	    delete rdr;
	    allocerr = true;
	    break;
	}
	readers += rdr;
    }
    if ( allocerr )
    {
	deletePtrSet( readers );
	uiMSG().error( tr("Cannot open all component volumes.") );
	return;
    }

    int ntrc = 0;
    int nsamp = 0;
    TypeSet<float> sample( mids.size(), 0 );
    bool geometrymismatch = false;
    while ( pca.nrSamples()<maxsamples )
    {
	SeisTrc trc0;
	if ( !readers[0]->get(trc0) ) break;
	const int n = trc0.size();
	ntrc++;

	// 每个体都必须推进到同一道（即使本道不采样），否则后续失配
	TypeSet<SeisTrc*> trcs( mids.size(), nullptr );
	SeisTrc* first = new SeisTrc;
	*first = trc0;
	trcs[0] = first;
	bool ok = true;
	for ( int c=1; c<mids.size(); c++ )
	{
	    SeisTrc* t = new SeisTrc;
	    if ( !readers[c]->get(*t) || t->size()!=n )
	    {
		delete t;
		ok = false;
		geometrymismatch = true;
		break;
	    }
	    trcs[c] = t;
	}
	if ( !ok )
	{
	    deletePtrSet( trcs );
	    break;
	}
	if ( n<2 || (ntrc % stride) )
	{
	    deletePtrSet( trcs );
	    continue;
	}

	// 逐样点组装 N 维向量：分量 c 的第 s 个样点
	for ( int s=0; s<n && pca.nrSamples()<maxsamples; s++ )
	{
	    for ( int c=0; c<mids.size(); c++ )
		sample[c] = trcs[c]->get( s, 0 );
	    pca.addSample( sample.arr() );
	    nsamp++;
	}
	deletePtrSet( trcs );
    }
    deletePtrSet( readers );

    if ( geometrymismatch )
    {
	uiMSG().warning( tr("Component volumes have mismatched geometry; "
			    "results may be unreliable.") );
    }

    log( tr("Collected %1 samples from %2 traces.").arg(pca.nrSamples())
			 .arg(ntrc) );
    if ( !pca.calculate() )
    {
	uiMSG().error( tr("PCA calculation failed. Need more samples than "
			  "the number of components.") );
	return;
    }

    BufferString method;
    GeoDevPCA::explain( method );

    BufferString rptnm = outfld_->text();
    if ( rptnm.isEmpty() ) rptnm = "PCA_components.txt";
    FilePath fp( GetDataDir(), rptnm.buf() );
    const BufferString fnm = fp.fullPath();
    od_ostream strm( fnm );
    if ( !strm.isOK() )
    {
	uiMSG().error( tr("Cannot write report: %1").arg(fnm.buf()) );
	return;
    }

    strm << "Multi-component PCA ranking report" << od_endl;
    strm << "===================================" << od_endl;
    strm << method.buf() << od_endl << od_endl;
    strm << "Samples used\t" << pca.nrSamples() << od_endl;
    strm << "Trace stride\t" << stride << od_endl;
    strm << "Traces scanned\t" << ntrc << od_endl << od_endl;
    strm << "Components:" << od_endl;
    for ( int c=0; c<mids.size(); c++ )
	strm << "  " << (c+1) << "\t" << nms.get(c).buf() << od_endl;
    strm << od_endl;
    strm << "PC\tEigenValue\tVarianceShare\tCumulativeShare" << od_endl;
    for ( int c=0; c<pca.nrComponents(); c++ )
    {
	strm << "PC" << (c+1) << "\t"
	     << pca.eigenValue(c) << "\t"
	     << pca.varianceShare(c)*100.0 << "%\t"
	     << pca.cumulativeShare(c)*100.0 << "%" << od_endl;
    }
    strm << od_endl;
    strm << "Loadings (variable x PC):" << od_endl;
    strm << "Variable";
    for ( int c=0; c<pca.nrComponents(); c++ )
	strm << "\tPC" << (c+1);
    strm << od_endl;
    for ( int v=0; v<pca.nrVars(); v++ )
    {
	TypeSet<float> load( pca.nrComponents(), 0 );
	pca.getComponentLoadings( v, load.arr() );
	strm << nms.get(v).buf();
	for ( int c=0; c<pca.nrComponents(); c++ )
	    strm << "\t" << load[c];
	strm << od_endl;
    }
    strm.close();

    log( tr("Report: %1").arg(fnm.buf()) );
    uiMSG().message( tr("PCA ranking completed. Report: %1").arg(fnm.buf()) );
}
