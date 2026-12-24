// 2026-12-24: a game that builds its messages with htmlText += in every frame had each text read, told as HTML and laid
// out again (Hack Slash Crawl: a quarter of its game code). HtmlRead keeps the last ones: the same answers must come
// back, also after the text, a format, the width or the default format changed in between.
package {
    import flash.text.HtmlRead;
    import flash.text.TextField;
    import flash.text.TextFormat;

    public class T_HtmlTextAgain {
        private static function build(t:TextField):void {
            t.htmlText = "";
            t.htmlText += "<font color='#FF0000'>red</font> and plain words that are long";
            t.htmlText += "</br>";
            t.htmlText += "<b>bold</b> last";
        }

        private static function say(t:TextField):void {
            trace(t.text.split("\r").join("|"), t.numLines, t.getTextFormat(0, 1).color, t.getTextFormat(4, 5).color,
                t.getTextFormat(t.length - 1, t.length).bold);
        }

        public static function run():void {
            var t:TextField = new TextField();
            t.multiline = true;
            t.wordWrap = true;
            t.width = 120;
            build(t);
            say(t);
            var html:String = t.htmlText;
            var lines:int = t.numLines;
            build(t);
            say(t);
            trace("same", t.htmlText == html, t.numLines == lines);
            var made:int = HtmlRead.made;
            build(t);
            trace("read again", HtmlRead.made - made);
            // changed in between: no old answer
            t.setTextFormat(new TextFormat(null, null, 0x00FF00), 0, 3);
            trace("green", t.htmlText != html, t.getTextFormat(0, 1).color);
            build(t);
            trace("red again", t.htmlText == html);
            t.width = 1000;
            trace("wide", t.numLines < lines);
            t.width = 120;
            trace("narrow", t.numLines == lines);
            t.textColor = 0x0000FF;
            trace("blue", t.getTextFormat(0, 1).color, t.htmlText != html);
            build(t);
            trace("default blue", t.getTextFormat(0, 1).color, t.getTextFormat(4, 5).color);
            t.defaultTextFormat = new TextFormat(null, 30);
            build(t);
            trace("large", t.getTextFormat(0, 1).size, t.numLines > lines);
            t.appendText("!");
            trace("appended", t.text.charAt(t.length - 1));
            t.multiline = false;
            t.htmlText = "a";
            trace("line", t.htmlText);
            t.multiline = true;
            trace("lines", t.htmlText);
            // more than are kept
            for (var i:int = 0; i < 200; i++) {
                t.htmlText = "<b>n" + i + "</b>";
            }
            trace(t.text, t.getTextFormat().bold);
            t.htmlText = "<b>n3</b>";
            trace(t.text);
        }
    }
}
