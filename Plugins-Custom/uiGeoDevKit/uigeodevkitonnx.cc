/*+
________________________________________________________________________

 Sihe U-Net ONNX inference wizard implementation.
________________________________________________________________________
-*/

#include "uigeodevkitonnx.h"

#include "uigeodevkitmod.h"

#include "bufstringset.h"
#include "ctxtioobj.h"
#include "filepath.h"
#include "ioman.h"
#include "ioobj.h"
#include "multiid.h"
#include "od_ostream.h"
#include "oddirs.h"
#include "ptrman.h"
#include "seisioobjinfo.h"
#include "seisread.h"
#include "seistrc.h"
#include "seistrctr.h"
#include "uibutton.h"
#include "uicombobox.h"
#include "uigeninput.h"
#include "uiioobjsel.h"
#include "uilabel.h"
#include "uimsg.h"
#include "uitextedit.h"

#include "geodevkitonnx.h"

#include <algorithm>
#include <vector>


static const int cPatchH = 208;
static const int cPatchW = 240;


uiGeoDevKitONNXDlg::uiGeoDevKitONNXDlg( uiParent* p )
    : uiDialog(p,uiDialog::Setup(tr("Sihe U-Net ONNX Inference"),
	 tr("C++ ONNX Runtime pipeline - placeholder weights unless replaced"),
	 mNoHelpKey))
{
    inpsel_ = new uiIOObjSel( this, mIOObjContext(SeisTrc),
			      tr("Input 3D seismic volume") );

    dirfld_ = new uiComboBox( this, "Inference source" );
    dirfld_->addItem( tr("Time slice (first 49920 traces)") );
    dirfld_->attach( alignedBelow, inpsel_ );

    slicefld_ = new uiGenInput( this, tr("Time sample index"),
				IntInpSpec(100) );
    slicefld_->attach( alignedBelow, dirfld_ );

    FilePath mdlpath( GetSoftwareDir(false) );
    mdlpath.add( "share" ).add( "GeoDevKit" ).add( "models" );
    FilePath realmdl( mdlpath ), phmdl( mdlpath );
    realmdl.add( "sihe_unet_real.onnx" );
    phmdl.add( "sihe_unet_placeholder.onnx" );
    mdlpath = realmdl.exists() ? realmdl : phmdl;
    modelfld_ = new uiGenInput( this, tr("ONNX model"),
				StringInpSpec(mdlpath.fullPath()) );
    modelfld_->attach( alignedBelow, slicefld_ );

    thrfld_ = new uiGenInput( this, tr("Probability threshold"),
			      FloatInpSpec(0.5f) );
    thrfld_->attach( alignedBelow, modelfld_ );

    FilePath outpath( GetDataDir() );
    outpath.add( "sihe_unet_probability.txt" );
    outfld_ = new uiGenInput( this, tr("Probability output (ASCII)"),
			      StringInpSpec(outpath.fullPath()) );
    outfld_->attach( alignedBelow, thrfld_ );

    uiLabel* note = new uiLabel( this, tr(
	"Output is a 208x240 'line' probability grid: row-major ASCII floats.") );
    note->attach( alignedBelow, outfld_ );

    runbut_ = new uiPushButton( this, tr("&Run ONNX inference"),
				mCB(this,uiGeoDevKitONNXDlg,runCB), true );
    runbut_->attach( alignedBelow, note );

    logfld_ = new uiTextEdit( this, "ONNX inference log", true );
    logfld_->setPrefHeightInChar( 10 );
    logfld_->attach( alignedBelow, runbut_ );
}


uiGeoDevKitONNXDlg::~uiGeoDevKitONNXDlg()
{
}


void uiGeoDevKitONNXDlg::log( const uiString& msg )
{
    BufferString txt = logfld_->text();
    txt.add( msg.getFullString() ).add( "\n" );
    logfld_->setText( txt.buf() );
}


void uiGeoDevKitONNXDlg::runCB( CallBacker* )
{
    const MultiID mid = inpsel_->key();
    if ( mid.isUdf() )
    {
	uiMSG().error( tr("Please select an input 3D seismic volume.") );
	return;
    }
    PtrMan<IOObj> inpobj = IOM().get( mid );
    if ( !inpobj ) { uiMSG().error(tr("Cannot open input volume.")); return; }
    SeisIOObjInfo sii( *inpobj );
    if ( !sii.isOK() || sii.is2D() )
    {
	uiMSG().error( tr("The selected object is not a 3D seismic volume.") );
	return;
    }

    BufferString errmsg;
    GeoDevONNXSession sess;
    if ( !sess.load(modelfld_->text(),errmsg) )
    {
	uiMSG().error( tr("Cannot load ONNX model:\n%1").arg(errmsg.buf()) );
	return;
    }
    log( tr("ONNX session loaded: %1").arg(modelfld_->text()) );

    const int sampleidx = slicefld_->getIntValue();
    const int npix = cPatchH*cPatchW;
    std::vector<float> img( npix, 0.f );

    SeisTrcReader rdr( mid, Seis::Vol );
    if ( !rdr.prepareWork() )
    {
	uiMSG().error( tr("Cannot prepare seismic reader.") );
	return;
    }
    SeisTrc trc;
    int nread = 0;
    for ( ; nread<npix; nread++ )
    {
	if ( !rdr.get(trc) ) break;
	const int sz = trc.size();
	img[nread] = (sampleidx>=0 && sampleidx<sz) ? trc.get(sampleidx,0) : 0.f;
    }
    if ( nread<npix )
    {
	uiMSG().error( tr("Not enough traces for a 208x240 patch (read %1).")
			.arg(nread) );
	return;
    }

    float mn = img[0], mx = img[0];
    for ( int i=0; i<npix; i++ ) { mn = std::min(mn,img[i]); mx = std::max(mx,img[i]); }
    const float scale = (mx-mn)>1e-6f ? 1.f/(mx-mn) : 0.f;
    for ( int i=0; i<npix; i++ ) img[i] = (img[i]-mn)*scale;
    log( tr("Input patch: 208x240, sample=%1, amplitude range %2..%3")
	 .arg(sampleidx).arg(mn).arg(mx) );

    std::vector<float> prob2( 2*npix, 0.f );
    if ( !sess.infer(img.data(),cPatchH,cPatchW,prob2.data(),(int)prob2.size(),errmsg) )
    {
	uiMSG().error( tr("ONNX inference failed:\n%1").arg(errmsg.buf()) );
	return;
    }
    log( tr("ONNX inference completed.") );

    const float* lineprob = prob2.data() + npix;
    float pmin = lineprob[0], pmax = lineprob[0], psum = 0.f;
    int nabove = 0;
    const float thr = thrfld_->getFValue();
    for ( int i=0; i<npix; i++ )
    {
	pmin = std::min( pmin, lineprob[i] );
	pmax = std::max( pmax, lineprob[i] );
	psum += lineprob[i];
	if ( lineprob[i]>=thr ) nabove++;
    }

    const BufferString outfnm = outfld_->text();
    od_ostream strm( outfnm.buf() );
    if ( !strm.isOK() )
    {
	uiMSG().error( tr("Cannot open output file: %1").arg(outfnm.buf()) );
	return;
    }
    strm << "# Sihe U-Net ONNX line probability, shape=208x240, row-major"
	 << od_endl;
    strm << "# threshold=" << thr << od_endl;
    for ( int r=0; r<cPatchH; r++ )
    {
	for ( int c=0; c<cPatchW; c++ )
	    strm << lineprob[r*cPatchW+c] << (c==cPatchW-1 ? '\n' : ' ');
    }
    strm.close();

    log( tr("Line probability: min=%1 max=%2 mean=%3, above threshold=%4")
	 .arg(pmin).arg(pmax).arg(psum/npix).arg(nabove) );
    log( tr("Output: %1").arg(outfnm.buf()) );
    uiMSG().message( tr("ONNX inference completed. %1 pixels above threshold.")
		     .arg(nabove) );
}
