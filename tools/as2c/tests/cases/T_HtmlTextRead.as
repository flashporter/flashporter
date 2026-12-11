// 2026-12-11: htmlText read back the plain text, so a game that builds a column with htmlText += had every value
// on one line (Microputt's score card: the pars "23234"). Flash reads back the text as paragraphs (<P>...</P>),
// so what is added after it starts a new line.
package {
    import flash.text.TextField;

    public class T_HtmlTextRead {
        public static function run():void {
            var t:TextField = new TextField();
            t.multiline = true;
            trace(t.htmlText == "");
            t.htmlText = "<textformat tabstops=''>";
            t.htmlText += "2";
            t.htmlText += "3";
            t.htmlText += "4";
            t.htmlText += "</textformat>";
            trace(t.text.split("\r").join("|"));
            trace(t.htmlText.indexOf("<P ALIGN=\"LEFT\">") >= 0, t.htmlText.indexOf("</P>") > 0);
            t.text = "a<b&c";
            t.htmlText = t.htmlText;
            trace(t.text);
        }
    }
}
