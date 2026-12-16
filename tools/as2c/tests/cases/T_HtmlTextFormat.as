// htmlText's tags set the format (TEXTFIELD_AUDIT Y3): the setter dropped every tag, so
// <font color="#FF0000" size="24"> left the colour 0 and the size 12. The field has one format here
// (TextField.as ADAPTATION), so it takes the format of the first character, the one getTextFormat(0, 1)
// gives in Flash.
package {
    import flash.text.TextField;
    import flash.text.TextFormat;

    public class T_HtmlTextFormat {
        public static function run():void {
            var t:TextField = new TextField();
            t.htmlText = '<font color="#FF0000" size="24">x</font>';
            trace(t.textColor, t.getTextFormat(0, 1).size);
            t.htmlText = "<b><i>bold</i></b> rest";
            var f:TextFormat = t.getTextFormat(0, 1);
            trace(f.bold, f.italic, f.underline);
            t.htmlText = "<b></b>plain";
            trace(t.getTextFormat(0, 1).bold);
            t.htmlText = "<p align='center'><font face='Arial' size='+2'><u>c</u></font></p>";
            f = t.getTextFormat(0, 1);
            trace(f.align, f.font, f.size, f.underline);
            t.htmlText = "a<font color='#00FF00'>b</font>";
            trace(t.textColor, t.text);
            t.htmlText = "<textformat leading='4'><a href='http://x/' target='_blank'>link</a></textformat>";
            f = t.getTextFormat(0, 1);
            trace(f.leading, f.url, f.target);
        }
    }
}
