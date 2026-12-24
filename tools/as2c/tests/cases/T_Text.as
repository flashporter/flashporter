package
{
	import flash.display.BitmapData;
	import flash.display.Sprite;
	import flash.geom.Matrix;
	import flash.text.TextField;
	import flash.text.TextFieldAutoSize;
	import flash.text.TextFormat;

	// flash.text.TextField written in AS3 (tools/as2c/lib/flash/text). The glyph sizes come from the
	// font file, so the checks are the Flash rules between the numbers: the 2-pixel gutter, autoSize
	// = text size + 4, word wrap at the width - 4, "\n" stored as "\r", htmlText without tags, the
	// defaults (100 x 100, Times New Roman 12), the error numbers; and that drawing sets pixels.
	public class T_Text
	{
		public static function run():void
		{
			var t:TextField = new TextField();
			trace(t.width, t.height, t.text == "", t.defaultTextFormat.font, t.defaultTextFormat.size, t.numLines);
			t.defaultTextFormat = new TextFormat("system", 8, 0xFFFFFF);
			t.text = "AB\nC";
			trace(t.text.length, t.text.charCodeAt(2), t.numLines, t.getLineText(0).split("\r").join("|"), t.getLineText(1), t.getLineOffset(1));
			var one:TextField = new TextField();
			one.defaultTextFormat = new TextFormat("system", 8);
			one.text = "A";
			var a:Number = one.textWidth;
			one.text = "B";
			var b:Number = one.textWidth;
			trace(a > 0, t.textWidth == a + b, t.textHeight == 2 * t.getLineMetrics(0).height);
			t.autoSize = TextFieldAutoSize.LEFT;
			trace(t.width == t.textWidth + 4, t.height == t.textHeight + 4);

			var w:TextField = new TextField();
			w.defaultTextFormat = new TextFormat("system", 8);
			w.text = "one two three four five six";
			var full:Number = w.textWidth;
			w.width = full / 2 + 4;
			w.wordWrap = true;
			trace(w.numLines > 1, w.textWidth <= w.width - 4, w.getLineText(0).charAt(0), w.getLineText(w.numLines - 1).length > 0);
			var joined:String = "";
			for (var i:int = 0; i < w.numLines; i++)
				joined += w.getLineText(i); // (each with the space it broke at: T_TextFlashValues)
			trace(joined == w.text);

			// the number of the text's picture stays while nothing that shows changes, and is another one after each change
			// (DisplayObject.drawContent keeps the picture; every text was drawn again in every frame)
			var kept:TextField = new TextField();
			kept.defaultTextFormat = new TextFormat("system", 8);
			kept.text = "one two three";
			var look:int = kept.contentCacheKey();
			kept.text = "one two three";
			kept.selectable = false;
			trace("same", kept.contentCacheKey() == look, look != -1);
			var changes:Array = [
				function():void { kept.text = "one two"; },
				function():void { kept.appendText("!"); },
				function():void { kept.textColor = 0xFF00; },
				function():void { kept.setTextFormat(new TextFormat("system", 16)); },
				function():void { kept.setTextFormat(new TextFormat(null, null, null, null, null, null, null, null, "center")); },
				function():void { kept.width = 33; },
				function():void { kept.height = 12; },
				function():void { kept.wordWrap = true; },
				function():void { kept.scrollV = 2; },
				function():void { kept.border = true; },
				function():void { kept.borderColor = 0x123456; },
				function():void { kept.background = true; },
				function():void { kept.backgroundColor = 0x123456; },
				function():void { kept.displayAsPassword = true; }];
			var seen:String = "";
			for each (var change:Function in changes) {
				change();
				seen += kept.contentCacheKey() != look && kept.contentCacheKey() == kept.contentCacheKey() ? "+" : "-";
				look = kept.contentCacheKey();
			}
			trace(seen);

			var h:TextField = new TextField();
			h.htmlText = "<p>a &amp; b</p><p><b>c</b></p>";
			trace(h.text.split("\r").join("|"), h.length);
			h.appendText("d");
			trace(h.text.split("\r").join("|"));
			try { h.text = null; } catch (e:TypeError) { trace(e.errorID); }
			try { h.getLineText(9); } catch (e2:RangeError) { trace(e2.errorID); }
			try { h.autoSize = "middle"; } catch (e3:ArgumentError) { trace(e3.errorID); }

			var bd:BitmapData = new BitmapData(40, 20, true, 0);
			var s:TextField = new TextField();
			s.defaultTextFormat = new TextFormat("system", 8, 0xFF0000);
			s.text = "HH";
			bd.draw(s);
			var lit:int = 0;
			var red:Boolean = true;
			for (var y:int = 0; y < 20; y++)
				for (var x:int = 0; x < 40; x++) {
					var p:uint = bd.getPixel32(x, y);
					if ((p >>> 24) > 0) {
						lit++;
						if ((p & 0xFFFFFF) != 0xFF0000)
							red = false;
					}
				}
			var shifted:BitmapData = new BitmapData(40, 20, true, 0);
			shifted.draw(s, new Matrix(1, 0, 0, 1, 10, 0));
			var lit2:int = 0;
			for (y = 0; y < 20; y++)
				for (x = 0; x < 10; x++)
					if ((shifted.getPixel32(x, y) >>> 24) > 0)
						lit2++;
			trace(lit > 0, red, lit2, bd.getPixel32(0, 0) >>> 24, bd.getPixel32(1, 1) >>> 24);
			var holder:Sprite = new Sprite();
			holder.addChild(s);
			var viaSprite:BitmapData = new BitmapData(40, 20, true, 0);
			viaSprite.draw(holder);
			var same:Boolean = true;
			for (y = 0; y < 20; y++)
				for (x = 0; x < 40; x++)
					if (viaSprite.getPixel32(x, y) != bd.getPixel32(x, y))
						same = false;
			trace(same, s.parent == holder);
		}
	}
}
