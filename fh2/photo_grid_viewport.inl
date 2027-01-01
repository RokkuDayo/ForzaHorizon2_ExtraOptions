// Let native focus drive a clipped full-size stack. Each of the last six
// rows advances the viewport by one item, without ScrollViewer's easing.
#define SHIFT(row,offset) "<DataTrigger Binding=\"{Binding IsKeyboardFocusWithin, ElementName=EOFocus" row "}\" Value=\"True\">" \
    "<Setter Property=\"Margin\" Value=\"0,-" offset ",0,0\"/></DataTrigger>"
static size_t effects_viewport(char *out,size_t n,size_t cap){
    const char *start=text_find_unique(out,n,"<ScrollViewer CanContentScroll=\"True\" Focusable=\"False\" Height=\"800\"");
    if(!start)return n;
    size_t left=n-(start-out);
    const char *panel=text_find(start,left,"<StackPanel ");
    const char *close=text_find(start,left,"</ScrollViewer>");
    if(!panel || !close || panel>=close)return n;
    const char *body=text_find(panel,close-panel,">");
    if(!body)return n;
    ++body;
    static const char open[]=
        "<Grid Height=\"800\" ClipToBounds=\"True\"><StackPanel Width=\"{StaticResource A_Double_Effects_Width}\" VerticalAlignment=\"Top\">"
        "<StackPanel.Style><Style TargetType=\"StackPanel\"><Style.Triggers>"
        SHIFT("0","72") SHIFT("1","152") SHIFT("2","232") SHIFT("3","304") SHIFT("4","336") SHIFT("5","416")
        "</Style.Triggers></Style></StackPanel.Style>";
    static const char *const keys[]={"ItemsSource=\"{Binding PhotoDriverChoices}\"","ItemsSource=\"{Binding PhotoLightsChoices}\"",
        "ItemsSource=\"{Binding PhotoTimeChoices}\"","Style=\"{StaticResource EO_PhotoHour}\"","ItemsSource=\"{Binding PhotoWeatherChoices}\"","ItemsSource=\"{Binding PhotoGridChoices}\""};
    char name[]="x:Name=\"EOFocus0\" ";
    size_t at[6],width=sizeof(name)-1;
    for(unsigned i=0;i<6;i++){
        const char *pos=text_find_unique(body,close-body,keys[i]);
        if(!pos || (i && (size_t)(pos-out)<=at[i-1]))return n;
        at[i]=pos-out;
    }
    if(n+sizeof(open)+6*width>cap)return n;
    memory_copy((char *)close,"</Grid>        ",15);
    for(int i=5;i>=0;--i){
        for(size_t j=n+1;j>at[i];--j)out[j-1+width]=out[j-1];
        name[15]='0'+i;
        memory_copy(out+at[i],name,width);
        n+=width;
    }
    size_t delta=sizeof(open)-1-(size_t)(body-start);
    for(size_t j=n+1;j>(size_t)(body-out);--j)out[j-1+delta]=out[j-1];
    memory_copy((char *)start,open,sizeof(open)-1);
    return n+delta;
}
#undef SHIFT
