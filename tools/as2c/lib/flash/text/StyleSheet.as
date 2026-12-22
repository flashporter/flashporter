// flash.text.StyleSheet: CSS-like styles for TextField.styleSheet. The console's text fields read the
// styles as plain objects (font/size/color...); the styles are kept here as getStyle returns copies
// (Bite Jacker's net.hires.debug.Stats sets and attaches one).
package flash.text
{
	import flash.events.EventDispatcher;

	public dynamic class StyleSheet extends EventDispatcher
	{
		private var _styles:Object = {};

		public function StyleSheet()
		{
			super();
		}

		public function get styleNames():Array
		{
			var out:Array = [];
			for (var key:String in _styles)
				out.push(key);
			return out;
		}

		public function clear():void
		{
			_styles = {};
		}

		private static function copyOf(o:Object):Object
		{
			var out:Object = {};
			if (o == null)
				return out;
			for (var k:String in o)
				out[k] = o[k];
			return out;
		}

		public function setStyle(styleName:String, styleObject:Object):void
		{
			if (styleName == null)
				return;
			_styles[styleName.toLowerCase()] = copyOf(styleObject);
		}

		public function getStyle(styleName:String):Object
		{
			if (styleName == null)
				return null;
			var found:* = _styles[styleName.toLowerCase()];
			if (found == null)
				return null;
			return copyOf(found as Object);
		}

		private static function strip(s:String):String
		{
			var a:int = 0;
			var b:int = s.length;
			while (a < b && s.charCodeAt(a) <= 32)
				a++;
			while (b > a && s.charCodeAt(b - 1) <= 32)
				b--;
			return s.substring(a, b);
		}

		public function parseCSS(CSSText:String):void
		{
			if (CSSText == null)
				return;
			var parts:Array = String(CSSText).split("}");
			for (var i:int = 0; i < parts.length; i++)
			{
				var rule:String = parts[i];
				var brace:int = rule.indexOf("{");
				if (brace < 0)
					continue;
				var selector:String = strip(rule.substring(0, brace));
				var body:String = rule.substring(brace + 1);
				var style:Object = {};
				var decls:Array = body.split(";");
				for (var j:int = 0; j < decls.length; j++)
				{
					var d:String = decls[j];
					var colon:int = d.indexOf(":");
					if (colon < 0)
						continue;
					var prop:String = strip(d.substring(0, colon));
					var val:String = strip(d.substring(colon + 1));
					if (prop.length > 0)
						style[prop] = val;
				}
				if (selector.length > 0)
					setStyle(selector, style);
			}
		}

		private static function parseColor(v:*):uint
		{
			var s:String = String(v);
			if (s.charAt(0) == "#")
				s = s.substring(1);
			if (s.length == 3)
				s = s.charAt(0) + s.charAt(0) + s.charAt(1) + s.charAt(1) + s.charAt(2) + s.charAt(2);
			return uint(parseInt(s, 16));
		}

		private static function parseNumber(v:*):Number
		{
			var n:Number = parseFloat(String(v));
			return isNaN(n) ? 0 : n;
		}

		public function transform(formatObject:Object):TextFormat
		{
			if (formatObject == null)
				return null;
			var f:TextFormat = new TextFormat();
			if (formatObject.color != null)
				f.color = parseColor(formatObject.color);
			if (formatObject.fontFamily != null)
				f.font = String(formatObject.fontFamily).split(",")[0];
			if (formatObject.fontSize != null)
				f.size = int(parseNumber(formatObject.fontSize));
			if (formatObject.fontWeight != null) {
				var weight:String = String(formatObject.fontWeight).toLowerCase();
				if (weight == "bold")
					f.bold = true;
				else if (weight == "normal")
					f.bold = false;
			}
			if (formatObject.fontStyle != null) {
				var style:String = String(formatObject.fontStyle).toLowerCase();
				if (style == "italic")
					f.italic = true;
				else if (style == "normal")
					f.italic = false;
			}
			if (formatObject.textAlign != null)
				f.align = String(formatObject.textAlign);
			if (formatObject.leading != null)
				f.leading = parseNumber(formatObject.leading);
			if (formatObject.letterSpacing != null)
				f.letterSpacing = parseNumber(formatObject.letterSpacing);
			return f;
		}
	}
}
