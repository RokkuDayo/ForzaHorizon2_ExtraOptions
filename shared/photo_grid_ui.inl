// PhotoGrid is a native integer spinner. Index zero restores the original camera UI.
static int grid_selection;
#define GRID_STYLE(tag,index) "<" tag ".Style><Style TargetType=\"{x:Type " tag "}\">" \
    "<Setter Property=\"Visibility\" Value=\"Collapsed\"/><Style.Triggers>" \
    "<DataTrigger Binding=\"{Binding PhotoGrid}\" Value=\"" index "\"><Setter Property=\"Visibility\" Value=\"Visible\"/>" \
    "</DataTrigger></Style.Triggers></Style></" tag ".Style>"
#define GRID_LAYER(index,transform,paths,color) "<Canvas Width=\"1920\" Height=\"1080\">" GRID_STYLE("Canvas",index) transform paths(color) "</Canvas>"
#define GUIDE(id,transform,paths,w,b) GRID_LAYER(w,transform,paths,"#FFFFFF") GRID_LAYER(b,transform,paths,"#000000")
static const char grid_overlay[]=
    "<Viewbox Stretch=\"Uniform\" Opacity=\"0.78\" Focusable=\"False\" "
#ifdef GRID_HORIZON
    "Visibility=\"{Binding Visibility, ElementName=StackPanel_CameraTelemetry}\">"
#else
    "Width=\"{StaticResource MaxSceneWidth}\" Height=\"{StaticResource MaxSceneHeight}\" "
    "Visibility=\"{Binding Visibility, ElementName=Grid_CameraTelemetry}\">"
#endif
    "<Grid Width=\"1920\" Height=\"1080\" ClipToBounds=\"True\">"
#include "shared/photo_grid_paths.inl"
    "</Grid></Viewbox>";
#undef GRID_LAYER
#ifdef GRID_HORIZON
static const char grid_gate[]="<Grid>" GRID_STYLE("Grid","0");
#else
static const char grid_gate[]="<Canvas Width=\"{StaticResource MaxSceneWidth}\" Height=\"{StaticResource MaxSceneHeight}\">" GRID_STYLE("Canvas","0");
#endif
#undef GRID_STYLE
