#define SHOW_PART(key) " Visibility=\"{Binding EO" key ", Converter={StaticResource A_FZBooleanToVisibilityConverter}}\""
#define PART_TEXT(label,color) "<local:FZTextBlock Style=\"{StaticResource A_Style_FZTextBlock_OptionText_Base}\" " \
    "Margin=\"20,0,0,0\" HorizontalAlignment=\"Left\" Color=\"{StaticResource A_Color_" color "_Text}\" Text=\"" label "\"/>"
#define PART_ROW(id,label) \
    "<Grid Height=\"47\" Margin=\"0,1\" Background=\"#F5FFFFFF\"" SHOW_PART("Has" #id) ">" \
    PART_TEXT(label,"Tile") \
    "<Grid Background=\"#FFFF591B\"" SHOW_PART("Select" #id) ">" PART_TEXT(label,"TileSelected") "</Grid>" \
    "<Grid Width=\"25\" Height=\"25\" HorizontalAlignment=\"Right\" Margin=\"0,0,20,0\">" \
    "<Viewbox><local:FZMaterial><local:FZMaterial.Style>" \
    "<Style TargetType=\"local:FZMaterial\" BasedOn=\"{StaticResource A_Style_FZMaterial_Circle}\">" \
    "<Setter Property=\"Color\" Value=\"{StaticResource A_Color_Tile_InactiveDots}\"/>" \
    "<Style.Triggers><DataTrigger Binding=\"{Binding EOSelect" #id "}\" Value=\"True\">" \
    "<Setter Property=\"Color\" Value=\"{StaticResource A_Color_TileSelected_Text}\"/>" \
    "</DataTrigger></Style.Triggers></Style></local:FZMaterial.Style></local:FZMaterial></Viewbox>" \
    "<local:FZMaterial Color=\"{StaticResource A_Color_Tile_Text}\" Margin=\"3,-4,-3,4\" " \
    "ImageSource=\"/ForzaUI;component/Textures/Anthem/A_Tick.png\"" SHOW_PART("Open" #id) "/></Grid></Grid>"

#define BUTTON_PATH(key) "Path=(local:ControllerButtonPanel." key "Description), RelativeSource={RelativeSource FindAncestor, AncestorType={x:Type ContentControl}}"
#define BUTTON(key) "<local:ControllerButtonControl x:Name=\"Button" key "\" Button=\"" key "\" Description=\"{Binding " BUTTON_PATH(key) "}\" " \
    "Visibility=\"{Binding " BUTTON_PATH(key) ", Converter={StaticResource A_StringVisConverter}}\" Reusable=\"True\"/>"
#define ENTER "<DataTrigger.EnterActions><BeginStoryboard><Storyboard>"
#define END_ENTER "</Storyboard></BeginStoryboard></DataTrigger.EnterActions>"
#define EXIT_ACTION "<DataTrigger.ExitActions><BeginStoryboard><Storyboard>"
#define END_EXIT "</Storyboard></BeginStoryboard></DataTrigger.ExitActions>"

#include "fh2/photo_grid_viewport.inl"

static size_t photo_parts_xaml(const char *src,size_t len,char *out,size_t cap){
    static const char footer[]=
        "Canvas.Bottom=\"0\" Canvas.Left=\"0\"><ContentControl.Template><ControlTemplate>"
        "<local:ControllerButtonPanel x:Name=\"DefaultHelpPanel\" Layout=\"RightToLeft\" HorizontalAlignment=\"Left\" Background=\"{x:Null}\">"
        BUTTON("A") BUTTON("B") BUTTON("X") BUTTON("Y")
        "<local:ControllerButtonControl x:Name=\"ButtonR3\" Button=\"R3\" Description=\"@eo:parts@\" Reusable=\"True\"" SHOW_PART("PartsPrompt") "/>"
        BUTTON("Back") BUTTON("LBumper") BUTTON("RBumper")
        "</local:ControllerButtonPanel></ControlTemplate></ContentControl.Template></ContentControl>";
    static const char overlay[]=
        "</Grid><ContentControl Focusable=\"False\"><ContentControl.Template><ControlTemplate>"
        "<Grid>"
        "<Grid x:Name=\"PartsPanel\" Visibility=\"Collapsed\" Opacity=\"0\">"
        "<local:FZMaterialGlassCapture/><local:FZMaterial Color=\"{StaticResource A_Color_ClearGlass}\" "
        "MinWidth=\"1920\" MinHeight=\"1080\" Preset=\"{DynamicResource A_FZMaterialPresetGlass_ScreenBlurMedium}\"/>"
        "<ContentControl Style=\"{StaticResource A_Style_ButtonBar}\"><ContentControl "
        "local:ControllerButtonPanel.ADescription=\"{local:Loc HelpButtons.IDS_Toggle}\" "
        "local:ControllerButtonPanel.BDescription=\"{local:Loc HelpButtons.IDS_Back}\" "
        "local:ControllerButtonPanel.XDescription=\"@eo:reset@\" Style=\"{StaticResource A_Style_ContentControl_DefaultButtonBar}\"/></ContentControl>"
        "<ContentControl Style=\"{StaticResource A_Style_ContentControl_ScreenTilt}\">"
        "<Grid Style=\"{StaticResource A_Style_ScreenSize}\"><StackPanel Width=\"550\" VerticalAlignment=\"Center\" HorizontalAlignment=\"Center\">"
        "<local:FZTextBlock Text=\"@EO:vehicleParts@\" Margin=\"6,0,0,14\" HorizontalAlignment=\"Left\" "
        "Style=\"{StaticResource A_Style_FZTextBlock_Heading_Large_Tight}\" Color=\"{StaticResource A_Color_Header_Text}\"/>"
        PHOTO_PARTS(PART_ROW)
        "</StackPanel></Grid></ContentControl></Grid></Grid><ControlTemplate.Triggers>"
        "<DataTrigger Binding=\"{Binding EOVehicleParts}\" Value=\"True\">"
        ENTER
        "<ObjectAnimationUsingKeyFrames Storyboard.TargetName=\"PartsPanel\" Storyboard.TargetProperty=\"(UIElement.Visibility)\">"
        "<DiscreteObjectKeyFrame KeyTime=\"0\" Value=\"{x:Static Visibility.Visible}\"/></ObjectAnimationUsingKeyFrames>"
        "<DoubleAnimation Storyboard.TargetName=\"PartsPanel\" Storyboard.TargetProperty=\"(UIElement.Opacity)\" From=\"0\" To=\"1\" Duration=\"0:0:0.16\"/>"
        END_ENTER
        EXIT_ACTION
        "<DoubleAnimation Storyboard.TargetName=\"PartsPanel\" Storyboard.TargetProperty=\"(UIElement.Opacity)\" From=\"1\" To=\"0\" Duration=\"0:0:0.12\"/>"
        "<ObjectAnimationUsingKeyFrames Storyboard.TargetName=\"PartsPanel\" Storyboard.TargetProperty=\"(UIElement.Visibility)\">"
        "<DiscreteObjectKeyFrame KeyTime=\"0\" Value=\"{x:Static Visibility.Visible}\"/><DiscreteObjectKeyFrame KeyTime=\"0:0:0.12\" Value=\"{x:Static Visibility.Collapsed}\"/></ObjectAnimationUsingKeyFrames>"
        END_EXIT "</DataTrigger>"
        "</ControlTemplate.Triggers></ControlTemplate></ContentControl.Template></ContentControl>";
    static const char wrapper[]="<Grid Visibility=\"{Binding EOVehicleParts, Converter={StaticResource A_FZBooleanToVisibilityConverter_Inverse}}\">";
    static const char old[]="Style=\"{StaticResource A_Style_ContentControl_DefaultButtonBar}\" />";
    // Use the full frame outside the scene padding. The telemetry panel is hidden
    // by all four hide/capture states and remains visible in Effects and Picture.
    static const char guides[]=
        "<Viewbox Stretch=\"Uniform\" Opacity=\"0.78\" Focusable=\"False\" "
        "Visibility=\"{Binding Visibility, ElementName=StackPanel_CameraTelemetry}\">"
        "<Grid Width=\"1920\" Height=\"1080\" ClipToBounds=\"True\">"
#include "fh2/photo_grid_paths.inl"
        "</Grid></Viewbox>";
    size_t n=driver_photo_grid_xaml(src,len,out,cap,fh2_localized_text(image)->grid->title);
    if(!n || n+sizeof(guides)+sizeof(overlay)+sizeof(footer)+sizeof(wrapper)+2048>=cap)return 0;
    // Hide the panel material only. The guides follow the outer stack's native visibility.
    static const char telemetry[]="<StackPanel x:Name=\"StackPanel_CameraTelemetry\"";
    static const char material[]="<local:FZMaterial ";
    static const char visible_when_off[]=SHOW_PART("GridOff") " ";
    const char *panel=text_find_unique(out,n,telemetry);
    if(panel){
        const char *background=text_find(panel,n-(panel-out),material);
        if(background){
            size_t at=background-out+sizeof(material)-1;
            for(size_t i=n+1;i>at;--i)out[i-1+sizeof(visible_when_off)-1]=out[i-1];
            memory_copy(out+at,visible_when_off,sizeof(visible_when_off)-1);
            n+=sizeof(visible_when_off)-1;
        }
    }
    // The native storyboards still control the reticle inside this visibility gate.
    static const char gate[]="<Grid" SHOW_PART("GridOff") ">";
    const char *reticle=text_find_unique(out,n,"<local:FZMaterial x:Name=\"FZMaterial_CameraReticle\"");
    if(reticle){
        const char *end=text_find(reticle,n-(reticle-out),"/>");
        if(end){
            size_t a=reticle-out,b=end-out+2,extra=sizeof(gate)-1+7;
            for(size_t i=n+1;i>b;--i)out[i-1+extra]=out[i-1];
            for(size_t i=b;i>a;--i)out[i-1+sizeof(gate)-1]=out[i-1];
            memory_copy(out+a,gate,sizeof(gate)-1);
            memory_copy(out+b+sizeof(gate)-1,"</Grid>",7);
            n+=extra;
        }
    }
    const char *root=text_find_unique(out,n,"<ContentControl x:Name=\"BottomBar\"");
    if(!root)return 0;
    size_t base=root-out;
    for(size_t j=n+1;j>base;--j)out[j-1+sizeof(guides)-1]=out[j-1];
    memory_copy(out+base,guides,sizeof(guides)-1);
    n+=sizeof(guides)-1;
    if(!n || n+sizeof(overlay)+sizeof(footer)+sizeof(wrapper)>cap)return n;
    n=effects_viewport(out,n,cap-sizeof(overlay)-sizeof(footer)-sizeof(wrapper));
    const char *bar=text_find_unique(out,n,old);
    const char *start=text_find_unique(out,n,"<ContentControl x:Name=\"BottomBar\"");
    if(!bar || !start || start>=bar)return n;
    size_t pos=n>6?n-6:0;
    while(pos && !text_find_unique(out+pos-1,7,"</Grid>"))--pos;
    if(!pos || out+pos<=bar)return n;
    // Work backwards so the three offsets continue to refer to the original page.
    size_t at[]={pos-1,(size_t)(bar-out),(size_t)(start-out)};
    const char *insert[]={overlay,footer,wrapper};
    size_t sizes[]={sizeof(overlay)-1,sizeof(footer)-1,sizeof(wrapper)-1};
    for(unsigned j=0;j<3;j++){
        size_t skip=j==1?sizeof(old)-1:0;
        for(size_t i=n+1;i>at[j]+skip;--i)out[i-1+sizes[j]-skip]=out[i-1];
        memory_copy(out+at[j],insert[j],sizes[j]);
        n+=sizes[j]-skip;
    }
    return localize_markup(out, n, cap, fh2_localized_text(image));
}

void photo_parts_refresh(void *page){
    if(!image || registered_image[PHOTO_PAGE]!=image)return;
    for(unsigned i=PART_PROPERTY;i<ARRAY_COUNT(properties);++i)
        property_changed(page,&properties[i]);
}
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) size_t Fh2TestPartsXaml(const char *in,size_t n,char *out,size_t cap){
    return photo_parts_xaml(in,n,out,cap);
}
#endif
