package
{
	import flash.display.Sprite;
	import flash.text.StyleSheet;
	import flash.text.TextField;
	import flash.text.TextFormat;

	public class TextFieldMarkup extends Sprite
	{
		public function TextFieldMarkup()
		{
			for each (var order:String in ["h", "hw", "wh"])
			{
				var t:TextField = field();
				t.autoSize = "left";
				t.text = "abc";
				for (var i:int = 0; i < order.length; i++)
				{
					if (order.charAt(i) == "w")
					{
						t.width = 100;
					}
					else
					{
						t.height = 35;
					}
				}
				t.autoSize = "none";
				trace(order, t.width, t.height);
			}

			for each (var html:String in ["<b>abc<\b>", "a < b", "a<foo>b</foo>c", "a&lt;b", "a<>b", "a<\b>b"])
			{
				t.htmlText = html;
				trace(t.length, "[" + t.text + "]");
			}

			t = field();
			t.multiline = true;
			for each (html in ["<p><font size='21' kerning='1'>a</font>b</p><p>c</p>",
					"<b><p>a</p></b>", "<p><b><font size='21'>a</font></b><br></p>",
					"<p align='right'><font size='21'>a</font></p><p align='center'>b</p>",
					"<li><font size='21'>a</font></li><p>b</p></p>",
					"<u><span><font size='21'>a</font></span></u><p>b</p>"])
			{
				t.htmlText = html;
				var ends:Array = [];
				for (i = 0; i < t.length; i++)
				{
					if (t.text.charCodeAt(i) == 13)
					{
							var end:TextFormat = t.getTextFormat(i, i + 1);
							ends.push([end.size, end.kerning, end.bold, end.align].join("/"));
					}
				}
				trace("paragraph breaks", ends.join(","));
			}

			var sheet:StyleSheet = new StyleSheet();
			sheet.setStyle(".styled", {fontSize: 18});
			sheet.setStyle("font", {fontStyle: "italic"});
			t.styleSheet = sheet;
			t.htmlText = "<p class='styled'><font size='21'>a</font></p><p>b</p>";
			trace("styled paragraph breaks", t.getTextFormat(1, 2).size, t.getTextFormat(3, 4).size);
			t.htmlText = "<p><font size='21'>a</font></p>";
			trace("unstyled font", t.getTextFormat(0, 1).italic, t.getTextFormat(1, 2).italic);

			t.htmlText = "<p class='styled'><font size='22'/></p><p>b</p>";
			trace("styled open font", t.getTextFormat(0, 1).size, t.getTextFormat(2, 3).size);

			for each (var aa:String in ["normal", "advanced"])
			{
				t = field();
				t.antiAliasType = aa;
				t.width = 64;
				t.height = 64;
				t.multiline = true;
				t.htmlText = "<u>  </u> <a href='event:go'><font color='#ff0000'><u>   </u></font></a><br>     ";
				var fmt:TextFormat = new TextFormat();
				fmt.underline = true;
				t.setTextFormat(fmt, t.length - 4, t.length - 1);
				t.x = aa == "normal" ? 0 : 80;
				addChild(t);

				t = field();
				t.antiAliasType = aa;
				t.text = " \t ";
				t.setTextFormat(fmt);
				t.x = aa == "normal" ? 0 : 80;
				t.y = 75;
				addChild(t);
			}
			for each (var scale:Number in [0.5, 1, 2])
			{
				t = field();
				t.htmlText = "<u>    </u>";
				t.x = 160;
				t.y = 25 * scale;
				t.scaleX = t.scaleY = scale;
				addChild(t);
			}

		}

		private function field():TextField
		{
			var t:TextField = new TextField();
			t.embedFonts = true;
			t.defaultTextFormat = new TextFormat("Probe", 20, 0x112233);
			return t;
		}
	}
}
