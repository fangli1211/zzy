/*+
________________________________________________________________________

 三维地震体 MODWT 选层重构向导实现（寺河工作台 C++ 原生版）
________________________________________________________________________
-*/

#include "uigeodevkitmodwt.h"

#include "uigeodevkitmod.h"

#include "bufstringset.h"
#include "callback.h"
#include "ctxtioobj.h"
#include "datainpspec.h"
#include "filepath.h"
#include "ioman.h"
#include "ioobj.h"
#include "multiid.h"
#include "od_ostream.h"
#include "oddirs.h"
#include "ptrman.h"
#include "seiscbvs.h"
#include "seisioobjinfo.h"
#include "seisread.h"
#include "seissingtrcproc.h"
#include "seistrc.h"
#include "seistrctr.h"
#include "uibutton.h"
#include "uicombobox.h"
#include "uigeninput.h"
#include "uiioobjsel.h"
#include "uilabel.h"
#include "uimsg.h"
#include "uitaskrunner.h"
#include "uitextedit.h"


// 每道 MODWT 处理回调：holder 持有引擎与选层掩码
class MODWTProc : public CallBacker
{
public:
    MODWTProc( GeoDevMODWT1D::Basis b,int level,const bool* mask )
	: engine_(b), level_(level)
    {
	for ( int i=0; i<=level; i++ ) mask_[i] = mask[i];
    }

    void setProc( SeisSingleTraceProc* p ) { proc_ = p; }

    void procCB( CallBacker* )
    {
	if ( !proc_ ) return;
	SeisTrc& trc = proc_->getTrace();
	const int n = trc.size();
	if ( n<2 ) return;

	TypeSet<float> sig; sig.setSize( n );
	for ( int idx=0; idx<n; idx++ ) sig[idx] = trc.get( idx, 0 );

	if ( !engine_.decompose(sig.arr(),n,level_) ) return;

	TypeSet<float> out; out.setSize( n );
	if ( !engine_.reconstruct(mask_,out.arr(),n) ) return;

	for ( int idx=0; idx<n; idx++ )
	    trc.set( idx, out[idx], 0 );
    }

private:
    GeoDevMODWT1D	engine_;
    int			level_;
    bool		mask_[20];
    SeisSingleTraceProc* proc_ = nullptr;
};


static bool createOutputObj( const char* nm, MultiID& outid )
{
    IOObjContext ctxt( mIOObjContext(SeisTrc) );
    ctxt.forread_ = false;
    ctxt.deftransl_ = CBVSSeisTrcTranslator::translKey();
    CtxtIOObj ctio( ctxt );
    ctio.setName( nm );
    IOM().getEntry( ctio );
    if ( !ctio.ioobj_ ) return false;
    IOM().commitChanges( *ctio.ioobj_ );
    outid = ctio.ioobj_->key();
    return true;
}


uiGeoDevKitMODWTDlg::uiGeoDevKitMODWTDlg( uiParent* p )
    : uiDialog(p,uiDialog::Setup(tr("3D Volume MODWT Reconstruction"),
	 tr("Sihe workbench a-trous MODWT: select MRA bands to reconstruct"),
	 mNoHelpKey))
{
    BufferStringSet basenames;
    GeoDevMODWT1D::getBasisNames( basenames );

    inpsel_ = new uiIOObjSel( this, mIOObjContext(SeisTrc),
			      tr("Input 3D seismic volume") );

    basefld_ = new uiComboBox( this, "Wavelet basis" );
    basefld_->addItems( basenames );
    basefld_->setCurrentItem( GeoDevMODWT1D::idxFromBasis(GeoDevMODWT1D::DB4) );
    basefld_->attach( alignedBelow, inpsel_ );

    levelfld_ = new uiGenInput( this, tr("Decomposition levels (1..L)"),
				IntInpSpec(5) );
    levelfld_->attach( alignedBelow, basefld_ );
    levelfld_->valuechanged.notify( mCB(this,uiGeoDevKitMODWTDlg,levelCB) );

    // 频带勾选：先建 8 个（最大级数），按 level 显示/隐藏
    uiGenInput* prev = levelfld_;
    for ( int i=0; i<8; i++ )
    {
	BufferString lbl( "D" ); lbl.add( i+1 );
	lbl.add( " (detail level " ).add( i+1 ).add( ")" );
	bandflds_[i] = new uiGenInput( this, tr(lbl.buf()), BoolInpSpec(false) );
	bandflds_[i]->attach( alignedBelow, prev );
	prev = bandflds_[i];
    }
    approxfld_ = new uiGenInput( this, tr("AJ (coarse approximation)"),
				 BoolInpSpec(true) );
    approxfld_->attach( alignedBelow, prev );

    outpfx_ = new uiGenInput( this, tr("Output name prefix"),
			      StringInpSpec("MODWT") );
    outpfx_->attach( alignedBelow, approxfld_ );

    infolbl_ = new uiLabel( this, tr(
	"MODWT does not decimate: all bands stay on the original grid. "
	"Circular boundary. Summing all bands reconstructs the input exactly.") );
    infolbl_->attach( alignedBelow, outpfx_ );

    runbut_ = new uiPushButton( this, tr("&Run reconstruction"),
			mCB(this,uiGeoDevKitMODWTDlg,runCB), true );
    runbut_->attach( alignedBelow, infolbl_ );

    logfld_ = new uiTextEdit( this, "MODWT run log", true );
    logfld_->setPrefHeightInChar( 10 );
    logfld_->attach( alignedBelow, runbut_ );

    levelCB( nullptr );
}


uiGeoDevKitMODWTDlg::~uiGeoDevKitMODWTDlg()
{
}


void uiGeoDevKitMODWTDlg::levelCB( CallBacker* )
{
    int level = levelfld_->getIntValue();
    if ( level<1 ) level=1;
    if ( level>8 ) level=8;
    for ( int i=0; i<8; i++ )
	bandflds_[i]->display( i<level );
}


void uiGeoDevKitMODWTDlg::log( const uiString& msg )
{
    BufferString txt = logfld_->text();
    txt.add( msg.getFullString() ).add( "\n" );
    logfld_->setText( txt.buf() );
}


void uiGeoDevKitMODWTDlg::runCB( CallBacker* )
{
    const MultiID mid = inpsel_->key();
    if ( mid.isUdf() )
    {
	uiMSG().error( tr("Please select an input 3D seismic volume.") );
	return;
    }
    PtrMan<IOObj> inpobj = IOM().get( mid );
    if ( !inpobj )
    {
	uiMSG().error( tr("Cannot open the selected input volume.") );
	return;
    }
    SeisIOObjInfo sii( *inpobj );
    if ( !sii.isOK() || sii.is2D() )
    {
	uiMSG().error( tr("The selected object is not a 3D seismic volume.") );
	return;
    }

    const int level = levelfld_->getIntValue();
    if ( level<1 || level>8 )
    {
	uiMSG().error( tr("Decomposition level must be between 1 and 8.") );
	return;
    }
    const GeoDevMODWT1D::Basis basis =
	GeoDevMODWT1D::basisFromIdx( basefld_->currentItem() );

    bool mask[20];
    TypeSet<int> bands;
    for ( int b=0; b<level; b++ )
    {
	mask[b] = bandflds_[b]->getBoolValue();
	if ( mask[b] ) bands += b;
    }
    mask[level] = approxfld_->getBoolValue();
    if ( mask[level] ) bands += level;

    if ( bands.isEmpty() )
    {
	uiMSG().error( tr("Select at least one band to reconstruct.") );
	return;
    }

    const BufferString pfx = outpfx_->text();
    log( tr("Starting MODWT reconstruction, level=%1").arg(level) );

    bool allok = true;
    int donecnt = 0;
    for ( int bi=0; bi<bands.size(); bi++ )
    {
	const int band = bands[bi];
	BufferString outnm = pfx;
	outnm.add( "_" );
	if ( band<level ) outnm.add( "D" ).add( band+1 );
	else outnm.add( "A" ).add( level );

	MultiID outid;
	if ( !::createOutputObj(outnm.buf(),outid) )
	{
	    log( tr("Cannot create output: %1").arg(outnm.buf()) );
	    allok = false;
	    break;
	}
	PtrMan<IOObj> outobj = IOM().get( outid );
	if ( !outobj ) { allok=false; break; }

	MODWTProc proc( basis, level, mask );
	SeisSingleTraceProc stp( *inpobj, *outobj, "GeoDevKit MODWT" );
	proc.setProc( &stp );
	stp.proctobedone_.notify( mCB(&proc,MODWTProc,procCB) );

	uiTaskRunner runner( this );
	if ( !runner.execute(stp) || !stp.isOK() )
	{
	    log( tr("Failed on band: %1").arg(outnm.buf()) );
	    allok = false;
	    break;
	}
	stp.proctobedone_.remove( mCB(&proc,MODWTProc,procCB) );
	donecnt++;
	log( tr("Completed: %1").arg(outnm.buf()) );
    }

    // 各层能量占比报告（抽样一道，写 ASCII）
    {
	GeoDevMODWT1D eng( basis );
	Seis::GeomType gt = Seis::Vol;
	SeisTrcReader rdr( mid, gt );
	if ( rdr.prepareWork() )
	{
	    SeisTrc trc;
	    if ( rdr.get(trc) && trc.size()>=2 )
	    {
		const int n = trc.size();
		TypeSet<float> sig; sig.setSize( n );
		for ( int idx=0; idx<n; idx++ ) sig[idx] = trc.get( idx, 0 );
		if ( eng.decompose(sig.arr(),n,level) )
		{
		    BufferString rptnm = pfx; rptnm.add( "_mra_energy.txt" );
		    FilePath fp( GetDataDir(), rptnm.buf() );
		    BufferString rptfnm = fp.fullPath();
		    od_ostream strm( rptfnm );
		    if ( strm.isOK() )
		    {
			strm << "MODWT MRA band energy shares (basis="
			     << GeoDevMODWT1D::basisName(basis)
			     << ", level=" << level << ")" << od_endl;
			for ( int b=0; b<=level; b++ )
			{
			    strm << (b<level ? BufferString("D").add(b+1)
					     : BufferString("A").add(level))
				 << "\t" << eng.bandEnergyShare(b)*100.0 << "%"
				 << od_endl;
			}
			log( tr("Energy report: %1").arg(rptfnm.buf()) );
		    }
		}
	    }
	}
    }

    if ( allok )
	uiMSG().message( tr("MODWT reconstruction completed. %1 volumes written.")
			 .arg(donecnt) );
    else
	uiMSG().warning( tr("MODWT reconstruction finished with errors. "
			    "See the run log.") );
}
