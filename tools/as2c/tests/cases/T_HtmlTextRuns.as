package
{
	import flash.display.BitmapData;
	import flash.text.TextField;
	import flash.text.TextFormat;

	// #131: htmlText's tags give each part of the text its own format, as Flash does. The field had one format, the
	// first character's: 'Score: <font color="#FF0000">10</font>' was all black, '<font color="#FF0000">Score:</font>
	// 10' all red. The values follow the AS3 documentation (setTextFormat / getTextFormat ranges, a line as high as its
	// highest part, the parts on one baseline); they were not tried in a Flash Player.
	public class T_HtmlTextRuns
	{
		// [leftmost red ink, rightmost dark ink, red pixels, dark pixels] of a drawn field
		private static function inks(t:TextField):Array
		{
			var b:BitmapData = new BitmapData(120, 40, true, 0);
			b.draw(t);
			var redLeft:int = 999, darkRight:int = -1, red:int = 0, dark:int = 0;
			for (var y:int = 0; y < b.height; y++)
				for (var x:int = 0; x < b.width; x++) {
					var p:uint = b.getPixel32(x, y);
					if (p >>> 24 == 0)
						continue;
					if ((p >> 16 & 0xFF) > 100 && (p >> 8 & 0xFF) < 50) {
						red++;
						if (x < redLeft)
							redLeft = x;
					} else if ((p >> 16 & 0xFF) < 50) {
						dark++;
						if (x > darkRight)
							darkRight = x;
					}
				}
			return [redLeft, darkRight, red, dark];
		}

		// the lowest row with ink between two columns
		private static function bottom(t:TextField, x0:int, x1:int):int
		{
			var b:BitmapData = new BitmapData(120, 60, true, 0);
			b.draw(t);
			var low:int = -1;
			for (var y:int = 0; y < b.height; y++)
				for (var x:int = x0; x < x1; x++)
					if (b.getPixel32(x, y) >>> 24 != 0)
						low = y;
			return low;
		}

		private static function field():TextField
		{
			var t:TextField = new TextField();
			t.defaultTextFormat = new TextFormat("system", 8, 0x000000);
			t.width = 120;
			return t;
		}

		public static function run():void
		{
			var t:TextField = field();
			t.htmlText = 'Score: <font color="#FF0000">10</font>';
			trace(t.text, t.textColor, t.getTextFormat(7, 8).color, t.getTextFormat(0, 6).color, t.getTextFormat().color);
			var k:Array = inks(t);
			trace(k[2] > 0, k[3] > 0, k[0] > k[1]); // red only right of "Score: "

			t.htmlText = '<font color="#FF0000">Score:</font> 10';
			trace(t.getTextFormat(0, 6).color, t.getTextFormat(7, 9).color, t.textColor);
			k = inks(t);
			trace(k[2] > 0, k[3] > 0, k[0] < k[1]);

			// setTextFormat over a range, and beginIndex alone: one character
			t.text = "abcdef";
			t.setTextFormat(new TextFormat(null, null, 0x00FF00), 2, 4);
			t.setTextFormat(new TextFormat(null, null, 0x0000FF), 5);
			trace(t.getTextFormat(2, 4).color, t.getTextFormat(0, 2).color, t.getTextFormat(4).color,
				t.getTextFormat(5).color, t.getTextFormat(1, 3).color);
			// over the whole text: every part
			t.setTextFormat(new TextFormat(null, null, null, true));
			trace(t.getTextFormat().bold, t.getTextFormat(2, 4).color);
			t.textColor = 0x123456;
			trace(t.getTextFormat().color, t.getTextFormat(5).color);
			// text set again: the default format, one part. textColor set the default format's color too, so that
			// color stays, here and in the htmlText below (T_TextColorKept)
			t.text = "plain";
			trace(t.getTextFormat().color, t.getTextFormat().bold);

			// a bigger part: the line as high as it, on one baseline
			var plain:TextField = field();
			plain.htmlText = "ac";
			var big:TextField = field();
			big.htmlText = '<font size="24">B</font>';
			t.htmlText = 'a<font size="24">B</font>c';
			trace(t.textHeight == big.textHeight, t.textHeight > plain.textHeight,
				t.textWidth == plain.textWidth + big.textWidth, t.getLineMetrics(0).ascent == big.getLineMetrics(0).ascent);
			var aw:int = plain.textWidth / 2;
			trace(bottom(t, 2, 2 + aw) == bottom(t, 2 + aw + 1, 2 + aw + big.textWidth - 1));
			trace(t.getTextFormat(1, 2).size, t.getTextFormat(0, 1).size, t.getTextFormat().size);

			// htmlText read back keeps the parts; += adds to them
			t.htmlText = t.htmlText;
			trace(t.text, t.getTextFormat(1, 2).size, t.getTextFormat(2, 3).size);
			t.htmlText = 'Score: <font color="#FF0000">10</font>';
			t.htmlText += '<font color="#0000FF">!</font>';
			trace(t.text, t.getTextFormat(7, 9).color, t.getTextFormat(9, 10).color, t.getTextFormat(0, 1).color);

			// replaced text takes the format of the first character it replaces
			t.htmlText = 'Score: <font color="#FF0000">10</font>';
			t.replaceText(7, 9, "250");
			trace(t.text, t.getTextFormat(7, 10).color, t.getTextFormat(0, 7).color);

			// the same text in the same formats again: the lines stay
			var lines:int = t.numLines;
			t.htmlText = 'Score: <font color="#FF0000">250</font>';
			t.htmlText = 'Score: <font color="#FF0000">250</font>';
			trace(t.numLines == lines, t.getTextFormat(7, 10).color);

			// a closing tag that closes no open tag changes nothing
			t.htmlText = '<font color="#FF0000">a</p>b</font>c';
			trace(t.text.split("\r").join("|"), t.getTextFormat(0, 3).color, t.getTextFormat(3, 4).color);

			// lines of their own heights: a field of two lines, the second with a bigger part
			var m:TextField = field();
			m.multiline = true;
			m.htmlText = 'one<br>two <font size="24">B</font>';
			var one:TextField = field();
			one.htmlText = "one";
			trace(m.numLines, m.getLineMetrics(0).height == one.getLineMetrics(0).height,
				m.getLineMetrics(1).ascent == big.getLineMetrics(0).ascent, m.textHeight == one.textHeight + big.textHeight);
			m.height = one.textHeight + 4;
			trace(m.maxScrollV, m.bottomScrollV);
		}
	}
}
