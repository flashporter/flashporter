package
{
	import flash.display.Sprite;
	import flash.text.StyleSheet;
	import flash.text.TextField;
	import flash.text.TextFormat;
	import flash.text.TextRun;

	// StyleSheet's parsing and a field it styles, getTextRuns and the
	// paragraph methods. Not replaceSelectedText: adl's, on a field without
	// focus, inserts at a point of its own that setSelection does not move.
	public class TextNatives extends Sprite
	{
		public function TextNatives()
		{
			sameAssignments();
			sheets();
			styled();
			runs();
			paragraphs();
			var field:TextField = new TextField();
			for each (var html:String in ["a<font size='20'>b<font size='24'>c</font>d</font>e",
					"a<font size='20'>b</font>c<font size='20'>d</font>e",
					"<a href='x' target='a'>a</a><font size='20'>b</font><a href='x' target='b'>c</a>d",
					"a<font size='20'>b</font><b>c</b>d", "a<font size='20'>b</font><textformat indent='4'>c</textformat>d"])
			{
				field.htmlText = html;
				trace("nested fonts", field.htmlText);
			}
			field.multiline = true;
			field.condenseWhite = true;
			field.htmlText = " <b> a </b> <i> b </i><br>  c&#32; d&nbsp; e ";
			trace("condensed HTML", field.text.split("\r").join("|"), field.getTextFormat(1, 2).bold);
			field.condenseWhite = false;
			trace("toggle after HTML", "[" + field.text.split("\r").join("|") + "]");
			field.condenseWhite = true;
			field.htmlText = "&#9;&#32;x  &#32;  y&#13;<b> z</b>";
			trace("condensed entities", field.text, field.length, field.getTextFormat(field.length - 1).bold);
			field.htmlText = "<li><b><br></b></li>x<font color='#113355'><br></font>";
			trace("empty bullet", field.htmlText);
		}

		private function sameAssignments():void
		{
			var t:TextField = new TextField();
			t.multiline = true;
			t.htmlText = "<b>a</b><i>b</i>";
			t.setSelection(1, 1);
			t.text = "ab";
			trace("same plain", t.getTextFormat(0, 1).bold, t.getTextFormat(1, 2).italic, t.selectionBeginIndex);

			t.defaultTextFormat = new TextFormat("Assigned");
			t.text = "ab";
			trace("same plain after default", t.getTextFormat(0, 1).font, t.selectionBeginIndex);

			t = new TextField();
			t.multiline = true;
			t.defaultTextFormat = new TextFormat("A", 12);
			t.htmlText = "<p>x</p>";
			t.replaceText(1, 2, "");
			t.htmlText = '<P ALIGN="LEFT"><FONT FACE="A" SIZE="12" COLOR="#000000" LETTERSPACING="0" KERNING="0">x</FONT></P>';
			trace("same literal HTML", t.length, t.selectionBeginIndex);

			for each (var html:String in ["<p>x</p>", "<li>x</li>", "<textformat indent='2'><p>x</p></textformat>"])
			{
				t.htmlText = html;
				t.replaceText(1, 2, "");
				var same:String = t.htmlText;
				t.htmlText = same;
				trace("same HTML", t.length, t.selectionBeginIndex);
				t.defaultTextFormat = new TextFormat();
				t.htmlText = same;
				trace("after default", t.length);
			}
			t.htmlText = "<b>x</b>y";
			t.setSelection(0, 1);
			t.styleSheet = new StyleSheet();
			trace("attached sheet", t.length, t.selectionEndIndex);
			t.htmlText = "<b>x</b>y";
			t.setSelection(0, 1);
			t.text = "xy";
			trace("same styled text", t.htmlText, t.selectionBeginIndex, t.selectionEndIndex);
			t.text = "uv";
			trace("changed styled text", t.htmlText, t.selectionBeginIndex);
			try
			{
				t.defaultTextFormat = new TextFormat();
			}
			catch (error:Error)
			{
				trace("styled default", error.errorID);
			}
		}

		private function style(o:Object):String
		{
			if (!o)
			{
				return String(o);
			}

			var keys:Array = [];
			for (var k:String in o)
			{
				keys.push(k + "=" + o[k]);
			}

			keys.sort();
			return "{" + keys.join(", ") + "}";
		}

		private function format(f:TextFormat):String
		{
			return [f.font, f.size, f.color, f.bold, f.italic, f.underline, f.align, f.leftMargin,
					f.leading, f.letterSpacing, f.kerning, f.display].join(" ");
		}

		private function sheets():void
		{
			var sheet:StyleSheet = new StyleSheet();
			sheet.parseCSS("/* a comment */ h1, .Big { font-size: 24px; color: #FF0000; font-family: sans-serif, Arial }\n" +
					"a:link { text-decoration: underline } KEY { margin-left: 5 } key { margin-left: 7 }");
			var names:Array = sheet.styleNames;
			names.sort();
			trace("names", names);
			trace("h1", style(sheet.getStyle("h1")));
			trace(".big", style(sheet.getStyle(".BIG")));
			trace("key", style(sheet.getStyle("key")));
			trace("missing", style(sheet.getStyle("missing")));
			trace("transform h1", format(sheet.transform(sheet.getStyle("h1"))));
			trace("transform odd", format(sheet.transform({leading: "x5", marginLeft: "3.7", color: "red",
								fontWeight: "bold", kerning: "true", display: "inline"})));
			trace("transform null", sheet.transform(null));
			sheet.parseCSS("broken { color: blue; }; this is not CSS");
			trace("after a broken sheet", style(sheet.getStyle("broken")));
			sheet.setStyle("Set", {color: "#00FF00"});
			trace("set", style(sheet.getStyle("set")));
			sheet.clear();
			trace("cleared", sheet.styleNames.length);

			var tf:TextFormat = new TextFormat();
			tf.leading = NaN;
			tf.indent = Infinity;
			trace("int NaN", tf.leading, tf.indent);
		}

		private function styled():void
		{
			var sheet:StyleSheet = new StyleSheet();
			sheet.setStyle(".red", {color: "#FF0000", fontWeight: "bold"});
			sheet.setStyle("p", {fontSize: "20"});
			sheet.setStyle("custom", {color: "#0000FF"});
			sheet.setStyle(".gone", {display: "none"});
			var field:TextField = new TextField();
			field.multiline = true;
			field.styleSheet = sheet;
			trace("sheet", field.styleSheet == sheet);
			field.htmlText = "<p>one <span class='red'>two</span></p><custom>three</custom>x<span class='gone'>hidden</span>y";
			trace("html", field.htmlText);
			trace("text", field.text.split("\r").join("|"));
			for each (var run:TextRun in field.getTextRuns())
			{
				trace("  run", run.beginIndex, run.endIndex, run.textFormat.size, run.textFormat.color,
						run.textFormat.bold);
			}

			field.text = "<span class='red'>as text</span>";
			trace("text as html", field.text, field.getTextFormat(0, 1).color);
			sheet.setStyle(".red", {color: "#00FF00"});
			trace("restyled", field.getTextFormat(0, 1).color);
			try
			{
				field.replaceSelectedText("x");
			}
			catch (e:Error)
			{
				trace("replaceSelectedText with a sheet", e.errorID);
			}
			try
			{
				field.replaceText(0, 1, "x");
			}
			catch (e:Error)
			{
				trace("replaceText with a sheet", e.errorID);
			}
			var hidden:TextField = new TextField();
			hidden.multiline = true;
			hidden.styleSheet = sheet;
			hidden.htmlText = "a<li class='gone'>b</li>c";
			trace("hidden list item", hidden.text.split("\r").join("|"), hidden.length);
			hidden.htmlText = "a<span class='gone'><li></li></span>c";
			trace("list item in hidden span", hidden.text.split("\r").join("|"));

			field.styleSheet = null;
			trace("no sheet", field.styleSheet, field.htmlText);
		}

		private function runs():void
		{
			var field:TextField = new TextField();
			field.text = "abcdef";
			var bold:TextFormat = new TextFormat();
			bold.bold = true;
			field.setTextFormat(bold, 2, 4);
			for each (var run:TextRun in field.getTextRuns())
			{
				trace("run", run.beginIndex, run.endIndex, run.textFormat.bold);
			}

			for each (run in field.getTextRuns(3, 5))
			{
				trace("part", run.beginIndex, run.endIndex, run.textFormat.bold);
			}

			trace("empty", field.getTextRuns(4, 4).length, new TextField().getTextRuns().length);
		}

		private function paragraphs():void
		{
			var field:TextField = new TextField();
			field.multiline = true;
			field.text = "one\ntwo\n";
			for each (var i:int in [-1, 0, 2, 3, 4, 7, 8, 9])
			{
				trace("paragraph", i, field.getFirstCharInParagraph(i), field.getParagraphLength(i));
			}
		}
	}
}
