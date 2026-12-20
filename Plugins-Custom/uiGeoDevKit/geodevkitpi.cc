/*+
________________________________________________________________________

 uiGeoDevKit —— 地质解释定制开发工具包 · 插件入口（P0 骨架）

 作用：
   1. 在「实用工具」菜单注入一个子菜单，作为后续 P1/P2/P3 所有定制
      向导的统一挂载点；
   2. 提供一个「工区与运行环境自检」对话框，用于确认插件确实被
      od_main 加载、并且当前挂载的是预期的工区数据。

 开发约定：
   - 本文件只负责插件生命周期与菜单，不写业务逻辑；具体功能请新建
     .cc/.h 并显式登记到本目录 CMakeLists.txt 的 OD_MODULE_SOURCES /
     OD_MODULE_INCFILES。
   - 所有面向用户的字符串必须走 tr()，中文翻译放在
     geodevkit_zh_CN.ts，构建时由 lrelease 生成 .qm。
   - 翻译包名为 "geodevkit"，与 .qm 文件名前缀保持一致。

 许可：基于 OpendTect (GPLv3+) 的衍生插件，按 GPLv3+ 交付完整源码。
________________________________________________________________________
-*/

// 必须最先包含自动生成的模块头：mExternC() 展开需要其中的
// Export_uiGeoDevKit / Extern_uiGeoDevKit 导出宏，同时它会带出
// 依赖模块（uiODMain 及其下层）的头文件。
#include "uigeodevkitmod.h"

#include "uigeodevkitinfo.h"
#include "uigeodevkitintersect.h"
#include "uigeodevkitexport.h"
#include "uigeodevkitcontour.h"
#include "uigeodevkitt2d.h"
#include "uigeodevkitbuildfault.h"
#include "uigeodevkitsectiondxf.h"
#include "uigeodevkitdwt.h"
#include "uigeodevkitmodwt.h"
#include "uigeodevkitattrib.h"
#include "geodevkitattrib.h"
#include "uigeodevkitpca.h"
#include "uigeodevkitonnx.h"
#include "uigeodevkitml.h"
#include "uigeodevkitmdi.h"
#include "uigeodevkitworkbench.h"
#include "uigeodevkitradar.h"
#include "uigeodevkitfomo.h"
#include "uigeodevkitlelmodel.h"
#include "uigeodevkitlelmodel3d.h"
#include "uigeodevkitfwi.h"
#include "uigeodevkitinv.h"
#include "uigeodevkitprestackinv.h"
#include "uigeodevkitinvhub.h"
#include "geodevkitinv.h"

#include "callback.h"
#include "commondefs.h"
#include "typeset.h"
#include "odplugin.h"
#include "ptrman.h"
#include "uimenu.h"
#include "uimsg.h"
#include "uiodmain.h"
#include "uiodmenumgr.h"
#include "uistring.h"
#include "uifiledlg.h"
#include "uigraphicsscene.h"
#include "uigraphicsviewbase.h"
#include "uigraphicsview.h"
#include "uiflatviewer.h"
#include "uiflatviewwin.h"
#include "uiodviewer2d.h"
#include "uiodviewer2dmgr.h"
#include "oddirs.h"
#include "bufstringset.h"
#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QTimer>
#include "survgeom.h"
#include "posgeomid.h"


mDefODPluginInfo(uiGeoDevKit)
{
    mDefineStaticLocalObject( PluginInfo, retpi, (
	"Geological Interpretation Toolkit",
	"OpendTect Custom Development",
	"Zhou Project Dev Team",
	"0.1.0",
	"P0 plugin skeleton for the customized geological interpretation "
	"system.\n"
	"Provides an environment self-check dialog and the common menu "
	"anchor for the P1/P2/P3 wizards." ))
    return &retpi;
}


/* uiPluginInitMgr 会在主窗口菜单重建、工区切换等时机回调。
   注意：菜单对象由 uiMenuMgr 接管所有权，这里不要持有 PtrMan，
   也不要在成员里保存可能失效的裸指针。 */
class uiGeoDevKitMgr : public uiPluginInitMgr
{ mTextTranslationClass(uiGeoDevKitMgr, "geodevkit")
public:
			uiGeoDevKitMgr();

private:

    void		dTectMenuChanged() override;

    void		showInfoDlg(CallBacker*);
    void		showIntersectDlg(CallBacker*);
    void		showExportDlg(CallBacker*);
    void		showContourDlg(CallBacker*);
    void		showT2DDlg(CallBacker*);
    void		exportSection(CallBacker*);
    void		showBuildFaultDlg(CallBacker*);
    void		showSectionDXFDlg(CallBacker*);
    void		showDWTDlg(CallBacker*);
    void		showMODWTDlg(CallBacker*);
    void		showPCADlg(CallBacker*);
    void		showONNXDlg(CallBacker*);
    void		showMLDlg(CallBacker*);
    void		showWorkbenchDlg(CallBacker*);
    void		showRadarDlg(CallBacker*);
    void		showFomoDlg(CallBacker*);
    void		showVelModelDlg(CallBacker*);
    void		showVelModel3DDlg(CallBacker*);
    void		showFWIDlg(CallBacker*);
    void		showInvDlg(CallBacker*);
    void		showPrestackDlg(CallBacker*);
    void		showInvHubDlg(CallBacker*);
    void		showAbout(CallBacker*);

    // 主窗口内标签页视窗（原生 3D 视窗 + Qt 原生标签栏）
    void		newTabbedView(CallBacker*);
    void		showTabbedView(CallBacker*);
    void		tileClassicViews(CallBacker*);
};


uiGeoDevKitMgr::uiGeoDevKitMgr()
    : uiPluginInitMgr()
{
    init();
}


void uiGeoDevKitMgr::dTectMenuChanged()
{
    // 该回调在软件启动、菜单重建、每次切换工区(surveyChanged)时都会触发。
    // 必须先查重并复用已存在的子菜单，否则每切一次工区就多挂一个同名菜单
    // （症状：实用工具下出现 2/3/… 个"地质解释定制工具包"）。
    // 写法对齐 ODT 官方 uiTut 插件的 dTectMenuChanged()。
    if ( !ODMainWin() )
	return;

    // 后续 P1/P2/P3 的向导动作统一加进这个子菜单，避免污染主菜单。
    uiMenu* utilmnu = appl().menuMgr().utilMnu();
    const uiAction* toolkitact = utilmnu->findAction(
				    tr("Geological Interpretation Toolkit") );
    uiMenu* mnu = toolkitact ?
		  cCast( uiAction*, toolkitact )->getMenu() : nullptr;
    if ( mnu )
    {
	TypeSet<int> oldids = mnu->ids();   // 拷贝一份，避免 remove 过程中引用失效
	mnu->removeActions( oldids );	    // 复用：清空旧的 action 再重建
    }
    else
	mnu = new uiMenu( &appl(), tr("Geological Interpretation Toolkit") );
    mnu->insertAction( new uiAction(
		tr("Seismic Interpretation Workbench..."),
		mCB(this,uiGeoDevKitMgr,showWorkbenchDlg) ) );
    mnu->insertAction( new uiAction(
		tr("Mine GPR Radar Data Import..."),
		mCB(this,uiGeoDevKitMgr,showRadarDlg) ) );
    mnu->insertAction( new uiAction(
		tr("Fomo Wavefield Forward Modelling..."),
		mCB(this,uiGeoDevKitMgr,showFomoDlg) ) );
    mnu->insertAction( new uiAction(
		tr("Layered Velocity Model Painter..."),
		mCB(this,uiGeoDevKitMgr,showVelModelDlg) ) );
    mnu->insertAction( new uiAction(
		tr("3D Velocity Model Painter..."),
		mCB(this,uiGeoDevKitMgr,showVelModel3DDlg) ) );
    mnu->insertAction( new uiAction(
		tr("统一反演工作台（叠后属性 + FWI + 叠前AVO，一个入口）..."),
		mCB(this,uiGeoDevKitMgr,showInvHubDlg) ) );
    mnu->insertAction( new uiAction(
		tr("叠前 AVO 同时反演（Zp/Zs/ρ · RockTrace 风格）..."),
		mCB(this,uiGeoDevKitMgr,showPrestackDlg) ) );
    mnu->insertAction( new uiAction(
		tr("Full Waveform Inversion (FWI)..."),
		mCB(this,uiGeoDevKitMgr,showFWIDlg) ) );
    mnu->insertAction( new uiAction(
		tr("叠后地震反演（井震标定/低频模型/P阻抗/VpVs）..."),
		mCB(this,uiGeoDevKitMgr,showInvDlg) ) );
    mnu->insertSeparator();
    mnu->insertAction( new uiAction(
		tr("Survey and Environment Check..."),
		mCB(this,uiGeoDevKitMgr,showInfoDlg) ) );
    mnu->insertAction( new uiAction(
		tr("Fault-Horizon Intersection..."),
		mCB(this,uiGeoDevKitMgr,showIntersectDlg) ) );
    mnu->insertAction( new uiAction(
		tr("Interpretation Export Center..."),
		mCB(this,uiGeoDevKitMgr,showExportDlg) ) );
    mnu->insertAction( new uiAction(
		tr("Contour Map Export..."),
		mCB(this,uiGeoDevKitMgr,showContourDlg) ) );
    mnu->insertAction( new uiAction(
		tr("Time-Depth Conversion Wizard..."),
		mCB(this,uiGeoDevKitMgr,showT2DDlg) ) );
    mnu->insertAction( new uiAction(
		tr("Export 2D Section Image..."),
		mCB(this,uiGeoDevKitMgr,exportSection) ) );
    mnu->insertAction( new uiAction(
		tr("Build Fault Surface from Sticks..."),
		mCB(this,uiGeoDevKitMgr,showBuildFaultDlg) ) );
    mnu->insertAction( new uiAction(
		tr("Export Section as Vector DXF..."),
		mCB(this,uiGeoDevKitMgr,showSectionDXFDlg) ) );
    mnu->insertAction( new uiAction(
		tr("3D Volume DWT Decomposition..."),
		mCB(this,uiGeoDevKitMgr,showDWTDlg) ) );
    mnu->insertAction( new uiAction(
		tr("3D Volume MODWT Reconstruction..."),
		mCB(this,uiGeoDevKitMgr,showMODWTDlg) ) );
    mnu->insertAction( new uiAction(
		tr("Multi-volume PCA Ranking..."),
		mCB(this,uiGeoDevKitMgr,showPCADlg) ) );
    mnu->insertAction( new uiAction(
		tr("U-Net ONNX Inference..."),
		mCB(this,uiGeoDevKitMgr,showONNXDlg) ) );
    mnu->insertAction( new uiAction(
		tr("About This Toolkit..."),
		mCB(this,uiGeoDevKitMgr,showAbout) ) );

    // 只有新建的子菜单才需要 addMenu（所有权交给 utilMnu）；
    // 复用已存在的菜单时不再 add，避免重复挂载。
    if ( !toolkitact )
	utilmnu->addMenu( mnu );

    // P3 占位：Analysis -> Machine Learning。
    // fillAnalMenu() 会 clear() 该菜单，但 dTectMnuChanged 在 fillAnalMenu
    // 之后 trigger，因此这里挂的子菜单不会被冲掉（uiodmenumgr.cc:1933-1938）。
    uiMenu* analmnu = appl().menuMgr().analMnu();
    const uiAction* mlact = analmnu->findAction( tr("Machine Learning") );
    uiMenu* mlmnu = mlact ? cCast( uiAction*, mlact )->getMenu() : nullptr;
    if ( mlmnu )
    {
	TypeSet<int> mlids = mlmnu->ids();
	mlmnu->removeActions( mlids );
    }
    else
	mlmnu = new uiMenu( &appl(), tr("Machine Learning") );
    mlmnu->insertAction( new uiAction(
		tr("Machine Learning Control Center (UI Shell)..."),
		mCB(this,uiGeoDevKitMgr,showMLDlg) ) );
    if ( !mlact )
	analmnu->addMenu( mlmnu );

    // 主窗口内标签页视窗：挂在「Scenes / 视窗」菜单下。
    // 只做视窗本身 —— 新建真正的 3D 视窗、切换原生标签栏、切回原有平铺，
    // 不带任何工具栏 / 图片 / 底图 / 状态栏等自定义 UI。
    // fillSceneMenu() 每次先 clear() 再重建，dTectMnuChanged 在 clear
    // 之后 trigger，因此这里挂的子菜单不会被冲掉（uiodmenumgr.cc:1935-1938）。
    uiMenu* scenemnu = appl().menuMgr().sceneMnu();
    const uiAction* tabact = scenemnu->findAction( tr("Tabbed Views (Custom)") );
    uiMenu* tabmnu = tabact ? cCast( uiAction*, tabact )->getMenu() : nullptr;
    if ( tabmnu )
    {
	TypeSet<int> tabids = tabmnu->ids();
	tabmnu->removeActions( tabids );
    }
    else
	tabmnu = new uiMenu( &appl(), tr("Tabbed Views (Custom)") );
    uiAction* newvact = new uiAction( tr("New Tabbed View..."),
		mCB(this,uiGeoDevKitMgr,newTabbedView) );
    newvact->setShortcut( "Ctrl+Alt+N" );
    tabmnu->insertAction( newvact );
    tabmnu->insertSeparator();
    tabmnu->insertAction( new uiAction( tr("Tabbed View"),
		mCB(this,uiGeoDevKitMgr,showTabbedView) ) );
    tabmnu->insertAction( new uiAction( tr("Tile Views (Classic)"),
		mCB(this,uiGeoDevKitMgr,tileClassicViews) ) );
    if ( !tabact )
	scenemnu->addMenu( tabmnu );
}


void uiGeoDevKitMgr::showInfoDlg( CallBacker* )
{
    uiGeoDevKitInfoDlg dlg( &appl() );
    dlg.go();
}


void uiGeoDevKitMgr::showIntersectDlg( CallBacker* )
{
    uiGeoDevKitIntersectDlg dlg( &appl() );
    dlg.go();
}


void uiGeoDevKitMgr::showExportDlg( CallBacker* )
{
    uiGeoDevKitExportDlg dlg( &appl() );
    dlg.go();
}


void uiGeoDevKitMgr::showContourDlg( CallBacker* )
{
    uiGeoDevKitContourDlg dlg( &appl() );
    dlg.go();
}


void uiGeoDevKitMgr::showT2DDlg( CallBacker* )
{
    uiGeoDevKitT2DDlg dlg( &appl() );
    dlg.go();
}


void uiGeoDevKitMgr::exportSection( CallBacker* )
{
    // 导出当前打开的 2D 剖面视图为 PNG。OpendTect 把层位/断层的叠加显示
    // 都渲染进 rgbCanvas().scene()，因此 saveAsImage 得到的图就是所见即所得
    // 的剖面，无需自己重画数据。
    if ( !appl().viewer2DMgrAvailable() ||
	 appl().viewer2DMgr().nr2DViewers()<1 )
    {
	uiMSG().message( tr("No 2D section viewer is open. Open a seismic "
			    "line in a 2D window first.") );
	return;
    }

    uiODViewer2D* vwr = nullptr;
    BufferStringSet lnm;
    TypeSet<Pos::GeomID> geomids;
    Survey::GM().getList( lnm, geomids, true );
    for ( int idx=0; idx<geomids.size(); idx++ )
    {
	vwr = appl().viewer2DMgr().find2DViewer( geomids[idx] );
	if ( vwr )
	    break;
    }
    if ( !vwr || !vwr->viewwin() || !vwr->viewwin()->nrViewers() )
    {
	uiMSG().message( tr("The open section has no renderable view.") );
	return;
    }

    BufferString deffnm( "section_" );
    deffnm.add( GetSurveyName() ).add( ".png" );
    uiFileDialog dlg( &appl(), false, GetProcFileName(deffnm.buf()),
		      "*.png", tr("Export 2D section as PNG") );
    if ( !dlg.go() )
	return;

    uiFlatViewer& flatvwr = vwr->viewwin()->viewer( 0 );
    uiGraphicsScene& scene = flatvwr.rgbCanvas().scene();
    scene.saveAsImage( dlg.fileName(), 1200, 800, 150 );
    uiMSG().message( tr("Section image exported successfully.") );
}


void uiGeoDevKitMgr::showBuildFaultDlg( CallBacker* )
{
    uiGeoDevKitBuildFaultDlg dlg( &appl() );
    dlg.go();
}


void uiGeoDevKitMgr::showSectionDXFDlg( CallBacker* )
{
    uiGeoDevKitSectionDXFDlg dlg( &appl() );
    dlg.go();
}


void uiGeoDevKitMgr::showDWTDlg( CallBacker* )
{
    uiGeoDevKitDWTDlg dlg( &appl() );
    dlg.go();
}


void uiGeoDevKitMgr::showMODWTDlg( CallBacker* )
{
    uiGeoDevKitMODWTDlg dlg( &appl() );
    dlg.go();
}


void uiGeoDevKitMgr::showPCADlg( CallBacker* )
{
    uiGeoDevKitPCADlg dlg( &appl() );
    dlg.go();
}


void uiGeoDevKitMgr::showONNXDlg( CallBacker* )
{
    uiGeoDevKitONNXDlg dlg( &appl() );
    dlg.go();
}


void uiGeoDevKitMgr::showMLDlg( CallBacker* )
{
    uiGeoDevKitMLCenterDlg dlg( &appl() );
    dlg.go();
}


void uiGeoDevKitMgr::showWorkbenchDlg( CallBacker* )
{
    // 非模态工作台：与参考 EXE 的「地震解释工作台」对应，两个模块标签
    // 共用同一份数据体，避免重复打开向导。
    uiGeoDevKitWorkbenchDlg::showWorkbench();
}


void uiGeoDevKitMgr::showRadarDlg( CallBacker* )
{
    // 矿井地质雷达 .dat 原生解析 + 导出 SEG-Y，供 OpendTect 导入。
    uiGeoDevKitRadarDlg::showDlg();
}


void uiGeoDevKitMgr::showFomoDlg( CallBacker* )
{
    // Fomo.jl 2D 声波波场正演：Julia 外部进程 + f32 交换。
    uiGeoDevKitFomoDlg::showDlg();
}


void uiGeoDevKitMgr::showVelModelDlg( CallBacker* )
{
    // 层状速度模型画图建模：独立打开（不带“应用到正演”按钮），
    // 也可从 Fomo 正演对话框的“打开画图建模器…”按钮打开并回传。
    uiGeoDevKitVelModelDlg::showDlg();
}


void uiGeoDevKitMgr::showVelModel3DDlg( CallBacker* )
{
    // 三维层状速度模型画图建模：切片视图 + Vp/Vs/密度 + 三维平面断层 + 震源。
    // 也可从 Fomo 正演对话框（3D 模式）的“打开三维画图建模器…”打开并回传。
    uiGeoDevKitVelModel3DDlg::showDlg();
}


void uiGeoDevKitMgr::showInvHubDlg( CallBacker* )
{
    // 统一反演工作台：叠后属性反演 + 全波形速度反演 + 叠前 AVO 同时反演，
    // 三个页签复用既有对话框，功能零改动；一个入口覆盖三条技术路线。
    uiGeoDevKitInvHubDlg::showDlg();
}


void uiGeoDevKitMgr::showPrestackDlg( CallBacker* )
{
    // 叠前 AVO 三参数同时反演：RockTrace 风格，多角联合最小二乘，
    // 内置 35Hz 反相子波（与 Jason Alba 独立验证对齐），写回 Zp/Zs/ρ/VpVs 四体。
    uiGeoDevKitPrestackDlg::showDlg();
}


void uiGeoDevKitMgr::showFWIDlg( CallBacker* )
{
    // 全波形反演：Python/numpy 或 Madagascar sffwi2d 外部进程 +
    // PNG/f32 结果交换，可把反演速度体直接写入当前工区。
    uiGeoDevKitFWIDlg::showDlg();
}


void uiGeoDevKitMgr::showInvDlg( CallBacker* )
{
    // 叠后地震反演（按《OpendTect 软件反演部分》流程）：
    // 井震标定与子波提取 -> 井控低频模型 -> 稀疏脉冲反演 ->
    // 写入工区 CBVS 时间域体 / 导出。
    uiGeoDevKitInvDlg::showDlg();
}


void uiGeoDevKitMgr::showAbout( CallBacker* )
{
    uiMSG().message( tr(
	"地质解释定制工具包（GeoDevKit）1.0\n"
	"OpendTect v8.1.0 外部插件 · 地质解释定制工具包\n\n"
	"已实现模块：\n"
	"· 地震解释工作台（DWT-U-Net 属性识别 + 数据体浏览）\n"
	"· 断层/层位交线、等值线、时深转换、剖面出图与 DXF 导出\n"
	"· 三维体 DWT / MODWT 分解重构、小波域属性、多体 PCA\n"
	"· U-Net / ONNX 推理、MATLAB 双后端\n"
	"· 波场正演 Fomo（2D/3D）、全波形反演 FWI（2D/3D 声波·弹性波）\n"
	"· 叠后地震反演（井震标定/低频模型/P阻抗/VpVs）与地质统计反演\n"
	"· 叠前 AVO 同时反演、矿井雷达数据导入\n\n"
	"深层 U-Net 权重为部署资产，需随交付单独放置。" ) );
}


void uiGeoDevKitMgr::newTabbedView( CallBacker* )
{
    GeoDevKitTabWin::newView();
}


void uiGeoDevKitMgr::showTabbedView( CallBacker* )
{
    GeoDevKitTabWin::setTabbed( true );
}


void uiGeoDevKitMgr::tileClassicViews( CallBacker* )
{
    GeoDevKitTabWin::tileViews();
}


mDefODInitPlugin(uiGeoDevKit)
{
    mDefineStaticLocalObject( PtrMan<uiGeoDevKitMgr>, theinst_,
				= new uiGeoDevKitMgr() );
    if ( !theinst_ )
	return "Cannot instantiate the uiGeoDevKit plugin";

    // 标签页视窗由「视窗 → 标签页视窗（定制）」菜单显式触发，
    // 插件加载时不对主窗口做任何改动，原生平铺视窗行为完全不变。
    // 仅当显式设置 OD_GEODEVKIT_TABBED=1 时才在启动后自动新建一个标签视窗。
    GeoDevKitTabWin::maybeAutoStart();

    // 注册小波域属性到属性引擎：计算侧 PF() + UI 侧 uiAF()
    Attrib::GeoDevWaveletAttrib::initClass();
    uiGeoDevWaveletAttrib::initClass();

    // 自动化验收用：OD_GEODEVKIT_WORKBENCH=1 时启动后自动弹出工作台。
    // 默认不设置则完全不影响 OpendTect 原有界面。
    const QByteArray wbstart = qgetenv("OD_GEODEVKIT_WORKBENCH");
    if ( wbstart=="1" || wbstart=="demo" || wbstart=="real" )
	QTimer::singleShot( 1800, [](){
	    uiGeoDevKitWorkbenchDlg::showWorkbench(); } );

    // 雷达数据导入向导：OD_GEODEVKIT_RADAR=1 时启动后自动弹出。
    if ( qgetenv("OD_GEODEVKIT_RADAR")=="1" )
	QTimer::singleShot( 2000, [](){
	    uiGeoDevKitRadarDlg::showDlg(); } );

    // Fomo 波场正演向导：OD_GEODEVKIT_FOMO=1 时启动后自动弹出。
    if ( qgetenv("OD_GEODEVKIT_FOMO")=="1" )
	QTimer::singleShot( 2500, [](){
	    uiGeoDevKitFomoDlg::showDlg(); } );

    // 画图建模器：OD_GEODEVKIT_VELMODEL=1 时启动后自动弹出。
    if ( qgetenv("OD_GEODEVKIT_VELMODEL")=="1" )
	QTimer::singleShot( 2600, [](){
	    uiGeoDevKitVelModelDlg::showDlg(); } );

    // 三维画图建模器：OD_GEODEVKIT_VELMODEL3D=1 时启动后自动弹出。
    if ( qgetenv("OD_GEODEVKIT_VELMODEL3D")=="1" )
	QTimer::singleShot( 2700, [](){
	    uiGeoDevKitVelModel3DDlg::showDlg(); } );

    // 统一反演工作台：OD_GEODEVKIT_INVHUB=<tab> 时启动后自动弹出并切到该页签。
    // (0=FWI, 1=叠前AVO, 2=叠后；按处理链顺序，对话框内解释为默认页签)
    const QByteArray ihenv = qgetenv("OD_GEODEVKIT_INVHUB");
    if ( !ihenv.isEmpty() )
	QTimer::singleShot( 2600, [](){
	    uiGeoDevKitInvHubDlg::showDlg(); } );

    // 全波形反演向导：OD_GEODEVKIT_FWI=1 时启动后自动弹出。
    if ( qgetenv("OD_GEODEVKIT_FWI")=="1" )
	QTimer::singleShot( 3000, [](){
	    uiGeoDevKitFWIDlg::showDlg(); } );

    // 叠后地震反演向导：OD_GEODEVKIT_INV=1 时启动后自动弹出。
    if ( qgetenv("OD_GEODEVKIT_INV")=="1" )
	QTimer::singleShot( 2800, [](){
	    uiGeoDevKitInvDlg::showDlg(); } );

    // 叠前 AVO 同时反演向导：OD_GEODEVKIT_PRESTACK=1 自动弹出；
    // OD_GEODEVKIT_PRESTACK_AUTO=<目录> 时对话框打开后自动跑一遍并截图。
    if ( qgetenv("OD_GEODEVKIT_PRESTACK")=="1" ||
	 !qgetenv("OD_GEODEVKIT_PRESTACK_AUTO").isEmpty() )
	QTimer::singleShot( 2900, [](){
	    uiGeoDevKitPrestackDlg::showDlg(); } );

    // 外部数据快速入库（验收用）：OD_GEODEVKIT_JASON_IMPORT=<dir>。
    const QByteArray jimp = qgetenv("OD_GEODEVKIT_JASON_IMPORT");
    if ( !jimp.isEmpty() )
	QTimer::singleShot( 3000, [jimp](){
	    const QString dir = QString::fromLocal8Bit( jimp );
	    QString rep, rep1, rep2;
	    QString cubenm = QStringLiteral("NorthSea_Seismic");
	    const QByteArray cubeenv = qgetenv("OD_GEODEVKIT_JASON_CUBE");
	    if ( !cubeenv.isEmpty() )
		cubenm = QString::fromLocal8Bit( cubeenv.constData() );
	    const bool ok1 = GeoDevInv::importJasonSeismic(
		dir, cubenm, rep1 );
	    const bool ok2 = GeoDevInv::importJasonWells( dir, rep2 );
	    rep = QStringLiteral("=== GeoDevInv Jason import ===\n");
	    rep += QStringLiteral("seismic: %1\n").arg( ok1 ? "OK" : "FAIL" )
		   + rep1 + "\n";
	    rep += QStringLiteral("wells: %1\n").arg( ok2 ? "OK" : "FAIL" )
		   + rep2 + "\n";
	    QFile f( QDir(dir).filePath(QStringLiteral("jason_import_report.txt")) );
	    if ( f.open(QIODevice::WriteOnly) )
	    {
		f.write( rep.toUtf8() );
		f.close();
	    }
	} );

    return nullptr; // nullptr 表示加载成功
}
