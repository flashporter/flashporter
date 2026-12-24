package
{
	// TextField and TextFormat (cases.ts): their defaults, htmlText as Flash
	// writes and reads it, formats over ranges, and what each refuses.
	import flash.display.*;
	import flash.text.*;
	import flash.utils.getQualifiedClassName;
	public class TextFields extends Sprite
	{
		public function TextFields()
		{
			var sized:TextField = new TextField();
			sized.scaleX = -2;
			sized.scaleY = 3;
			sized.width = 20.033;
			sized.height = 10.087;
			trace("scaled size", sized.width, sized.height, sized.getRect(sized));
			sized.scaleX = 0;
			sized.width = 30;
			sized.scaleX = 1;
			trace("width set at zero scale", sized.width);
			sized.scaleY = 1;
			sized.width = 100;
			sized.height = 30;
			for each (var angle:Number in [20, -20])
			{
				sized.rotation = angle;
				trace("rotated size", angle, sized.width, sized.height);
			}

			sized.rotation = 0;
			sized.width = 0.05;
			sized.height = 0.15;
			sized.scaleX = 0.5;
			sized.scaleY = -0.5;
			sized.x = 0.05;
			trace("half-twip edges", sized.width, sized.height);
			sized.scaleX = 1;
			sized.width = Infinity;
			trace("overflow width", sized.width, sized.getRect(sized).x);
			sized.width = 107374170;
			sized.scaleX = 2;
			trace("overflow transformed width", sized.width);

			var f:TextFormat = new TextFormat();
			trace("format", f.font, f.size, f.color, f.bold, f.italic, f.underline, f.url, f.target, f.align, f.leftMargin, f.rightMargin, f.indent, f.leading, f.blockIndent, f.letterSpacing, f.kerning, f.bullet, f.tabStops, f.display);
			var g:TextFormat = new TextFormat("Verdana", 14, 0xFF0000, true, false, true, "http://x", "_blank", "center", 1, 2, 3, 4);
			trace("format2", g.font, g.size, g.color, g.bold, g.italic, g.underline, g.url, g.target, g.align, g.leftMargin, g.rightMargin, g.indent, g.leading);
			g.size = 12.7;
			g.color = -1;
			g.leading = -3.5;
			g.letterSpacing = 1.5;
			trace("format3", g.size, g.color, g.leading, g.letterSpacing);
			try
			{
				g.align = "bogus";
			}
			catch (err:Error)
			{
				trace("align", getQualifiedClassName(err), err.errorID);
			}
			try
			{
				g.display = "bogus";
				trace("display ok", g.display);
			}
			catch (err:Error)
			{
				trace("display", getQualifiedClassName(err), err.errorID);
			}
			g.align = null;
			g.font = null;
			g.bold = null;
			trace("nulls", g.align, g.font, g.bold);
			var t:TextField = new TextField();
			trace("field", t.width, t.height, t.text == "", t.length, t.border, t.borderColor, t.background, t.backgroundColor, t.multiline, t.wordWrap, t.type, t.embedFonts, t.autoSize, t.selectable, t.textColor, t.maxChars, t.displayAsPassword, t.condenseWhite, t.antiAliasType, t.gridFitType, t.sharpness, t.thickness, t.restrict, t.numLines, t.scrollV, t.maxScrollV, t.scrollH);
			var d:TextFormat = t.defaultTextFormat;
			trace("default", d.font, d.size, d.color, d.bold, d.italic, d.underline, d.url, d.target, d.align, d.leftMargin, d.rightMargin, d.indent, d.leading, d.blockIndent, d.letterSpacing, d.kerning, d.bullet);
			trace("html empty", t.htmlText);
			t.text = "abc";
			trace("html", t.htmlText);
			var e:TextFormat = t.getTextFormat();
			trace("got", e.font, e.size, e.color, e.bold, e.align, e.leading);
			t.textColor = 0x336699;
			trace("textColor", t.textColor, t.getTextFormat().color, t.defaultTextFormat.color);
			var b:TextFormat = new TextFormat();
			b.bold = true;
			b.size = 20;
			t.setTextFormat(b);
			trace("after set", t.getTextFormat().bold, t.getTextFormat().size, t.defaultTextFormat.bold, t.htmlText);
			t.appendText("de");
			trace("append", t.text, t.getTextFormat(3, 5).bold, t.getTextFormat(0, 3).bold, t.getTextFormat().bold);
			var x:TextField = new TextField();
			x.defaultTextFormat = new TextFormat("Courier", 10, 0x00FF00);
			x.text = "hi";
			var probe:TextField = new TextField();
			probe.defaultTextFormat = new TextFormat("Courier");
			var emptyFace:TextFormat = new TextFormat("");
			probe.defaultTextFormat = emptyFace;
			probe.text = "a";
			probe.setTextFormat(emptyFace);
			trace("empty face", emptyFace.font == "", probe.defaultTextFormat.font, probe.getTextFormat().font);
			for each (var aa:Number in [0.123456789, Infinity, -Infinity, NaN])
			{
				probe.sharpness = aa;
				probe.thickness = aa;
				trace("antialias controls", probe.sharpness, probe.thickness);
			}
			for each (var color:String in ["abc", "#g", "#0", "#123456789abcdefa", "#  -ff", "#0xf", "#aBq"])
			{
				probe.htmlText = "<font color='#123456'><font color='" + color + "'>x</font></font>";
				trace("font color", color, probe.getTextFormat(0, 1).color.toString(16));
			}
			for each (var size:String in ["1.9", " +3", "+ 3", "+003x", "0x15", "128", "2147483654", "99999999999999999999999"])
			{
				probe.htmlText = "<font size='20'><font size='" + size + "'>a</font></font>";
				trace("HTML font size", size, probe.getTextFormat().size);
			}
			var ranges:TextField = new TextField();
			for each (var contents:String in ["", "abc"])
			{
				ranges.text = contents;
				for each (var bounds:Array in [[-1, -1], [0, 0], [1, 1], [0, 1], [3, 3], [-1, 0], [0, -1]])
				{
					try
					{
						trace("get range", contents.length, bounds, ranges.getTextFormat(bounds[0], bounds[1]).size);
					}
					catch (rangeError:RangeError)
					{
						trace("get range", contents.length, bounds, rangeError.errorID);
					}
					try
					{
						ranges.setTextFormat(new TextFormat("Courier", 18), bounds[0], bounds[1]);
						trace("set range", contents.length, bounds, "ok");
					}
					catch (setError:RangeError)
					{
							trace("set range", contents.length, bounds, setError.errorID);
					}
				}
			}
			ranges.text = "abc";
			ranges.setTextFormat(new TextFormat(null, 10), 0);
			ranges.setTextFormat(new TextFormat(null, 20), 1);
			ranges.setTextFormat(new TextFormat(null, 30), 2);
			trace("single-character ranges", ranges.getTextFormat(0).size, ranges.getTextFormat(1, -1).size, ranges.getTextFormat(2).size);
			ranges.setTextFormat(new TextFormat(null, 40), 1, -1);
			trace("single-character replacement", ranges.getTextFormat(0).size, ranges.getTextFormat(1).size, ranges.getTextFormat(2).size);
			trace("dtf", x.getTextFormat().font, x.getTextFormat().size, x.getTextFormat().color, x.htmlText);
			x.htmlText = "<b>bo</b>ld <font color='#ff0000' size='20'>red</font><br>next<p>para</p>&amp;&lt;";
			trace("set html", x.text.split("\r").join("|"), x.length, x.htmlText);
			x.multiline = true;
			x.htmlText = "<p>one</p><p>two</p>";
			trace("multi html", x.text.split("\r").join("|"));
			x.text = "a\nb\rc";
			trace("newlines", x.text.split("\r").join("|"), x.length);
			for each (var bad:Array in [["type", "bogus"], ["autoSize", "bogus"], ["antiAliasType", "x"], ["gridFitType", "x"]])
			{
				try
				{
					x[bad[0]] = bad[1];
					trace(bad[0], "ok", x[bad[0]]);
				}
				catch (err:Error)
				{
					trace(bad[0], getQualifiedClassName(err), err.errorID);
				}
			}
			x.type = "input";
			x.border = true;
			x.borderColor = 0x123456;
			x.background = true;
			x.backgroundColor = 0xABCDEF;
			x.wordWrap = true;
			x.embedFonts = true;
			x.autoSize = "left";
			x.selectable = false;
			trace("set", x.type, x.border, x.borderColor, x.background, x.backgroundColor, x.wordWrap, x.embedFonts, x.autoSize, x.selectable);
			var y:TextField = new TextField();
			y.multiline = true;
			y.htmlText = "<p align='center'>one</p><textformat leading='4' indent='3'><p>two <i>it</i><u>und</u> <a href='http://a' target='_self'><b><i>link</i></b></a></p></textformat><li>dot</li>";
			trace("rich", y.text.split("\r").join("|"), y.htmlText);
			var z:TextFormat = new TextFormat();
			z.italic = true;
			z.underline = true;
			z.url = "u";
			z.leftMargin = 5;
			y.setTextFormat(z, 0, 2);
			trace("partial", y.htmlText);
			trace("mixed", y.getTextFormat(0, 5).italic, y.getTextFormat(0, 5).align, y.getTextFormat(0, 5).leading);
			try
			{
				t.getTextFormat(5, 2);
				trace("reverse ok");
			}
			catch (err:Error)
			{
				trace("reverse", getQualifiedClassName(err), err.errorID);
			}
			try
			{
				t.getTextFormat(0, 99);
				trace("past ok");
			}
			catch (err:Error)
			{
				trace("past", getQualifiedClassName(err), err.errorID);
			}
			try
			{
				t.setTextFormat(null);
				trace("null fmt ok");
			}
			catch (err:Error)
			{
				trace("null fmt", getQualifiedClassName(err), err.errorID);
			}
			try
			{
				t.text = null;
				trace("null text ok");
			}
			catch (err:Error)
			{
				trace("null text", getQualifiedClassName(err), err.errorID);
			}
		}
	}
}
