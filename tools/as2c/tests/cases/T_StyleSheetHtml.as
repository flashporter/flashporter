// TextField.styleSheet puts a StyleSheet's styles on htmlText's tags (2026-12-23): the sheet was kept and never read, every
// text came out in the default format, and parseCSS left "font-size" under that name instead of fontSize, so transform did not
// find it. The rules are the ActionScript reference's (StyleSheet, TextField.styleSheet).
package {
	import flash.text.StyleSheet;
	import flash.text.TextField;
	import flash.text.TextFormat;

	public class T_StyleSheetHtml {
		// the text with each part's size, colour and b, i, u
		private static function parts(t:TextField):String {
			var out:String = "";
			var last:String = null;
			for (var i:int = 0; i < t.length; i++) {
				var f:TextFormat = t.getTextFormat(i, i + 1);
				var now:String = f.size + "/" + uint(f.color).toString(16) + (f.bold ? "b" : "") + (f.italic ? "i" : "") + (f.underline ? "u" : "");
				if (now != last) {
					out += "[" + now + "]";
				}
				last = now;
				out += t.text.charAt(i) == "\r" ? "|" : t.text.charAt(i);
			}
			return out;
		}

		private static function field(css:StyleSheet):TextField {
			var t:TextField = new TextField();
			t.multiline = true;
			t.defaultTextFormat = new TextFormat("_sans", 12, 0);
			t.styleSheet = css;
			return t;
		}

		private static function wrong(what:Function):void {
			try {
				what();
				trace("no error");
			} catch (e:Error) {
				trace(e.errorID);
			}
		}

		public static function run():void {
			var css:StyleSheet = new StyleSheet();
			css.parseCSS("/* a sheet */ p { font-size: 20px; color: #ff0000 } .Big, .loud{font-size:30;font-weight:bold}\n" +
				"title { font-family: 'Arial', sans-serif; text-decoration: underline; margin-left: 5px; text-indent: 7; kerning: true }");
			trace(css.styleNames.sort());
			var p:Object = css.getStyle("p");
			trace(p.fontSize, p.color, css.getStyle(".loud").fontWeight, css.getStyle("title").textDecoration);
			var f:TextFormat = css.transform(css.getStyle("title"));
			trace(f.font, f.underline, f.leftMargin, f.indent, f.kerning, f.bold);
			trace(css.transform({fontFamily: "monospace"}).font, css.transform({fontFamily: "serif"}).font);
			// more for a style that is there: the others stay; null takes it away
			css.parseCSS("p{color:#0000FF}");
			trace(css.getStyle("p").fontSize, css.getStyle("p").color);
			css.setStyle(".loud", null);
			trace(css.getStyle(".loud"));

			var t:TextField = field(css);
			t.htmlText = "a<p>b<span class='big'>c</span>d</p><title>e</title><i>f</i>";
			trace(parts(t));
			// attributes go over the style; class on a paragraph
			t.htmlText = "<p class=\"big\">x<font color=\"#00FF00\">y</font></p>z";
			trace(parts(t));
			// what was set comes back
			trace(t.htmlText);
			// display, and links
			css.setStyle("hidden", {display: "none"});
			css.setStyle("box", {display: "block"});
			css.setStyle("a:link", {color: "#123456"});
			t.htmlText = "1<hidden>2<b>3</b></hidden>4<box>5</box>6 <a href=\"event:go\">7</a>";
			trace(parts(t));
			// no sheet: the same HTML without styles
			t.styleSheet = null;
			t.htmlText = "a<p>b</p><title>c</title>";
			trace(parts(t));
			t.styleSheet = css;
			trace(parts(t));
			wrong(function():void { t.setTextFormat(new TextFormat("_sans", 5)); });
			wrong(function():void { t.defaultTextFormat = new TextFormat("_sans", 5); });
			wrong(function():void { t.replaceText(0, 1, "x"); });
			t.styleSheet = null;
			wrong(function():void { t.replaceText(0, 1, "x"); });
		}
	}
}
