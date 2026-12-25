// What ActionScript 2 has of Flash 8's classes (flash.display.BitmapData, flash.geom, flash.filters, TextFormat), for as3/avm1_flash.inc: the
// player holds them as ActionScript 3 objects and asks here for what a dynamic call cannot do. port.py links it into every AVM1 game.
package flash.display
{
	import flash.filters.BevelFilter;
	import flash.filters.BlurFilter;
	import flash.filters.ColorMatrixFilter;
	import flash.filters.ConvolutionFilter;
	import flash.filters.DropShadowFilter;
	import flash.filters.GlowFilter;
	import flash.filters.GradientBevelFilter;
	import flash.filters.GradientGlowFilter;
	import flash.filters.SwfFilter;
	import flash.geom.ColorTransform;
	import flash.geom.Matrix;
	import flash.geom.Point;
	import flash.geom.Rectangle;
	import flash.net.URLLoader;
	import flash.text.TextField;
	import flash.text.TextFormat;
	import flash.text.TextLineMetrics;
	import flash.xml.Avm1Document;
	import flash.xml.XMLNode;

	public class Avm1Flash
	{
		private static function num(a:Array, i:int, other:Number):Number
		{
			return i < a.length && a[i] !== undefined ? Number(a[i]) : other;
		}

		private static function yes(a:Array, i:int, other:Boolean):Boolean
		{
			return i < a.length && a[i] !== undefined ? Boolean(a[i]) : other;
		}

		private static function text(a:Array, i:int, other:String):String
		{
			return i < a.length && a[i] is String ? a[i] : other;
		}

		private static function any(a:Array, i:int):Object
		{
			return i < a.length ? a[i] : null;
		}

		// Geometry comes and goes as its numbers in an Array: the player has Point, Rectangle, Matrix and ColorTransform of its own
		private static function matrix(a:Object):Matrix
		{
			var n:Array = a as Array;
			return n == null ? null : new Matrix(n[0], n[1], n[2], n[3], n[4], n[5]);
		}

		private static function rect(a:Object):Rectangle
		{
			var n:Array = a as Array;
			return n == null ? null : new Rectangle(n[0], n[1], n[2], n[3]);
		}

		private static function point(a:Object):Point
		{
			var n:Array = a as Array;
			return n == null ? null : new Point(n[0], n[1]);
		}

		private static function tint(a:Object):ColorTransform
		{
			var n:Array = a as Array;
			return n == null ? null : new ColorTransform(n[0], n[1], n[2], n[3], n[4], n[5], n[6], n[7]);
		}

		// clip.scrollRect, clip.transform.matrix, .colorTransform; .concatenatedMatrix is read only
		public static function getOf(d:DisplayObject, name:String):Array
		{
			if (name == "scrollRect") {
				var r:Rectangle = d.scrollRect;
				return r == null ? null : [r.x, r.y, r.width, r.height];
			}
			if (name == "colorTransform") {
				var c:ColorTransform = d.transform.colorTransform;
				return [c.redMultiplier, c.greenMultiplier, c.blueMultiplier, c.alphaMultiplier, c.redOffset, c.greenOffset, c.blueOffset, c.alphaOffset];
			}
			var m:Matrix = name == "matrix" ? d.transform.matrix : d.transform.concatenatedMatrix;
			return m == null ? null : [m.a, m.b, m.c, m.d, m.tx, m.ty];
		}

		public static function setOf(d:DisplayObject, name:String, a:Array):void
		{
			if (name == "scrollRect")
				d.scrollRect = rect(a);
			else if (a != null && name == "colorTransform")
				d.transform.colorTransform = tint(a);
			else if (a != null && name == "matrix")
				d.transform.matrix = matrix(a);
		}

		// a filter the timeline placed: its colours (RGB, alpha, ratio of each), then its numbers
		public static function placedFilter(kind:int, quality:int, flags:int, colors:int, values:Array):Object
		{
			var color:Array = [], alpha:Array = [], ratio:Array = [];
			for (var i:int = 0; i < colors; i++) {
				color.push(uint(values[3 * i]));
				alpha.push(values[3 * i + 1]);
				ratio.push(values[3 * i + 2]);
			}
			return SwfFilter.make(kind, quality, flags, color, alpha, ratio, values.slice(3 * colors));
		}

		// new flash.x.Name(a...); null: no such class
		public static function make(name:String, a:Array):Object
		{
			switch (name) {
				case "BitmapData":
					var w:Number = num(a, 0, 0), h:Number = num(a, 1, 0);
					if (!(w >= 1 && h >= 1 && w <= 2880 && h <= 2880)) // (ActionScript 2 throws nothing)
						return null;
					return new BitmapData(int(w), int(h), yes(a, 2, true), uint(num(a, 3, 0xFFFFFFFF)));
				case "BlurFilter":
					return new BlurFilter(num(a, 0, 4), num(a, 1, 4), int(num(a, 2, 1)));
				case "GlowFilter":
					return new GlowFilter(uint(num(a, 0, 0xFF0000)), num(a, 1, 1), num(a, 2, 6), num(a, 3, 6), num(a, 4, 2), int(num(a, 5, 1)), yes(a, 6, false), yes(a, 7, false));
				case "DropShadowFilter":
					return new DropShadowFilter(num(a, 0, 4), num(a, 1, 45), uint(num(a, 2, 0)), num(a, 3, 1), num(a, 4, 4), num(a, 5, 4), num(a, 6, 1), int(num(a, 7, 1)),
						yes(a, 8, false), yes(a, 9, false), yes(a, 10, false));
				case "BevelFilter":
					return new BevelFilter(num(a, 0, 4), num(a, 1, 45), uint(num(a, 2, 0xFFFFFF)), num(a, 3, 1), uint(num(a, 4, 0)), num(a, 5, 1), num(a, 6, 4), num(a, 7, 4),
						num(a, 8, 1), int(num(a, 9, 1)), text(a, 10, "inner"), yes(a, 11, false));
				case "GradientGlowFilter":
					return new GradientGlowFilter(num(a, 0, 4), num(a, 1, 45), any(a, 2) as Array, any(a, 3) as Array, any(a, 4) as Array, num(a, 5, 4), num(a, 6, 4),
						num(a, 7, 1), int(num(a, 8, 1)), text(a, 9, "inner"), yes(a, 10, false));
				case "GradientBevelFilter":
					return new GradientBevelFilter(num(a, 0, 4), num(a, 1, 45), any(a, 2) as Array, any(a, 3) as Array, any(a, 4) as Array, num(a, 5, 4), num(a, 6, 4),
						num(a, 7, 1), int(num(a, 8, 1)), text(a, 9, "inner"), yes(a, 10, false));
				case "ConvolutionFilter":
					return new ConvolutionFilter(num(a, 0, 0), num(a, 1, 0), any(a, 2) as Array, num(a, 3, 1), num(a, 4, 0), yes(a, 5, true), yes(a, 6, true),
						uint(num(a, 7, 0)), num(a, 8, 0));
				case "ColorMatrixFilter":
					return new ColorMatrixFilter(any(a, 0) as Array);
				case "TextFormat":
					return new TextFormat(any(a, 0) as String, any(a, 1), any(a, 2), any(a, 3), any(a, 4), any(a, 5), any(a, 6) as String, any(a, 7) as String, any(a, 8) as String,
						any(a, 9), any(a, 10), any(a, 11), any(a, 12));
			}
			return null;
		}

		// a method of a BitmapData, clips given as their display objects; undefined: the plain call does it
		public static function bitmapCall(b:BitmapData, name:String, a:Array):*
		{
			switch (name) {
				case "draw":
					if (any(a, 0) is BitmapData)
						b.draw(a[0] as BitmapData, matrix(any(a, 1)), tint(any(a, 2)), any(a, 3) as String, rect(any(a, 4)), yes(a, 5, false));
					else if (any(a, 0) is DisplayObject)
						b.draw(a[0] as DisplayObject, matrix(any(a, 1)), tint(any(a, 2)), any(a, 3) as String, rect(any(a, 4)), yes(a, 5, false));
					return true;
				case "copyPixels":
					if (any(a, 0) is BitmapData)
						b.copyPixels(a[0] as BitmapData, rect(any(a, 1)), point(any(a, 2)), any(a, 3) as BitmapData, point(any(a, 4)), yes(a, 5, false));
					return true;
				case "getPixel":
					return b.getPixel(int(num(a, 0, 0)), int(num(a, 1, 0)));
				case "getPixel32": // (a signed number there)
					return int(b.getPixel32(int(num(a, 0, 0)), int(num(a, 1, 0))));
				case "setPixel":
					b.setPixel(int(num(a, 0, 0)), int(num(a, 1, 0)), uint(num(a, 2, 0)));
					return true;
				case "setPixel32":
					b.setPixel32(int(num(a, 0, 0)), int(num(a, 1, 0)), uint(num(a, 2, 0)));
					return true;
				case "fillRect":
					b.fillRect(rect(any(a, 0)), uint(num(a, 1, 0)));
					return true;
				case "floodFill":
					b.floodFill(int(num(a, 0, 0)), int(num(a, 1, 0)), uint(num(a, 2, 0)));
					return true;
				case "colorTransform":
					b.colorTransform(rect(any(a, 0)), tint(any(a, 1)));
					return true;
				case "scroll":
					b.scroll(int(num(a, 0, 0)), int(num(a, 1, 0)));
					return true;
				case "clone":
					return b.clone();
				case "dispose":
					b.dispose();
					return true;
				case "hitTest":
					return b.hitTest(point(any(a, 0)), uint(num(a, 1, 1)), any(a, 2) is Array ? (a[2].length == 2 ? point(a[2]) : rect(a[2])) : any(a, 2), point(any(a, 3)), uint(num(a, 4, 1)));
			}
			return undefined;
		}

		public static function bitmapGet(b:BitmapData, name:String):*
		{
			return name == "width" ? b.width : name == "height" ? b.height : name == "rectangle" ? [0, 0, b.width, b.height] : name == "transparent" ? b.transparent : undefined;
		}

		// attachBitmap: the picture in the clip that was made for it
		public static function attach(to:DisplayObjectContainer, b:BitmapData, snapping:String, smooth:Boolean):void
		{
			to.addChild(new Bitmap(b, snapping != null ? snapping : "auto", smooth));
		}

		// startDrag(target, lock, left, top, right, bottom)
		public static function drag(of:Sprite, lock:Boolean, box:Array):void
		{
			var r:Rectangle = null;
			if (box != null)
				r = new Rectangle(Math.min(box[0], box[2]), Math.min(box[1], box[3]), Math.abs(box[2] - box[0]), Math.abs(box[3] - box[1]));
			of.startDrag(lock, r);
		}

		// beginGradientFill, lineGradientStyle: alphas are 0..100, m: a matrix's six numbers, or [x, y, w, h, r] of {matrixType: "box"}
		public static function gradient(g:Graphics, line:Boolean, type:String, colors:Array, alphas:Array, ratios:Array, m:Object, spread:String):void
		{
			var parts:Array = [];
			for (var i:int = 0; i < alphas.length; i++)
				parts.push(alphas[i] / 100);
			var box:Array = m as Array;
			var at:Matrix = box != null && box.length == 6 ? matrix(box) : null;
			if (box != null && box.length == 5) {
				at = new Matrix();
				at.createGradientBox(box[2], box[3], box[4], box[0], box[1]);
			}
			if (line)
				g.lineGradientStyle(type, colors, parts, ratios, at, spread != null ? spread : "pad");
			else
				g.beginGradientFill(type, colors, parts, ratios, at, spread != null ? spread : "pad");
		}

		// setTextFormat(format), (index, format), (begin, end, format): the format comes last there
		public static function format(t:TextField, a:Array):void
		{
			var f:TextFormat = any(a, a.length - 1) as TextFormat;
			if (f == null)
				return;
			if (a.length == 1)
				t.setTextFormat(f);
			else if (a.length == 2)
				t.setTextFormat(f, int(a[0]), int(a[0]) + 1);
			else
				t.setTextFormat(f, int(a[0]), int(a[1]));
		}

		// the text of a file that came with the game; null: it did not
		public static function gameText(url:String):String
		{
			url = URLLoader.gameFile(url.split("?")[0]);
			var text:String = url != "" && URLLoader.isLocal(url) ? NativeFile.read(url) : null;
			return text != null && text.charCodeAt(0) == 0xFEFF ? text.substr(1) : text;
		}

		public static function xmlDocument():Avm1Document
		{
			return new Avm1Document();
		}

		public static function xmlNode(type:int, value:String):XMLNode
		{
			return new XMLNode(type, value);
		}

		// TextFormat.getTextExtent(text, width): [width, height, ascent, descent, textFieldWidth, textFieldHeight]
		public static function extent(f:TextFormat, text:String, width:Object):Array
		{
			var t:TextField = new TextField();
			t.defaultTextFormat = f;
			t.multiline = true;
			if (width != null) {
				t.width = Number(width);
				t.wordWrap = true;
			}
			t.text = text;
			var line:TextLineMetrics = t.getLineMetrics(0);
			return [t.textWidth, t.textHeight, line.ascent, line.descent, width != null ? Number(width) : t.textWidth + 4, t.textHeight + 4];
		}

		public static function newFormat(t:TextField, f:TextFormat):void
		{
			if (f != null)
				t.defaultTextFormat = f;
		}
	}
}
