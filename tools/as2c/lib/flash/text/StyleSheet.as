// flash.text.StyleSheet: CSS-like styles for TextField.styleSheet (TextField.htmlText puts them on its tags); the styles are
// kept here and getStyle returns copies (Bite Jacker's net.hires.debug.Stats sets and attaches one).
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
			if (styleObject == null)
				delete _styles[styleName.toLowerCase()];
			else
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

		// "font-size" is the style object's fontSize
		private static function propertyName(css:String):String
		{
			var words:Array = css.toLowerCase().split("-");
			for (var i:int = 1; i < words.length; i++)
				words[i] = String(words[i]).charAt(0).toUpperCase() + String(words[i]).substring(1);
			return words.join("");
		}

		private static function withoutComments(css:String):String
		{
			var at:int = css.indexOf("/*");
			while (at >= 0) {
				var end:int = css.indexOf("*/", at + 2);
				css = css.substring(0, at) + (end < 0 ? "" : " " + css.substring(end + 2));
				at = css.indexOf("/*", at);
			}
			return css;
		}

		// "a, .b { ... }": the properties are added to the styles of these names, which keep their others
		public function parseCSS(CSSText:String):void
		{
			if (CSSText == null)
				return;
			var parts:Array = withoutComments(CSSText).split("}");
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
						style[propertyName(prop)] = val;
				}
				var names:Array = selector.split(",");
				for (var n:int = 0; n < names.length; n++) {
					var name:String = strip(names[n]);
					if (name.length == 0)
						continue;
					var whole:Object = getStyle(name);
					if (whole == null)
						whole = {};
					for (var k:String in style)
						whole[k] = style[k];
					setStyle(name, whole);
				}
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

		// the first font of a list; CSS's own names for a kind of font are Flash's device fonts
		private static function fontOf(list:String):String
		{
			var first:String = strip(list.split(",")[0]);
			var quote:String = first.charAt(0);
			if (first.length > 1 && (quote == "\"" || quote == "'") && first.charAt(first.length - 1) == quote)
				first = first.substring(1, first.length - 1);
			var kind:String = first.toLowerCase();
			return kind == "mono" || kind == "monospace" ? "_typewriter" : kind == "sans-serif" ? "_sans" : kind == "serif" ? "_serif" : first;
		}

		public function transform(formatObject:Object):TextFormat
		{
			if (formatObject == null)
				return null;
			var f:TextFormat = new TextFormat();
			if (formatObject.color != null)
				f.color = parseColor(formatObject.color);
			if (formatObject.fontFamily != null)
				f.font = fontOf(String(formatObject.fontFamily));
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
			if (formatObject.kerning != null)
				f.kerning = String(formatObject.kerning).toLowerCase() == "true" || parseNumber(formatObject.kerning) != 0;
			if (formatObject.textDecoration != null)
				f.underline = String(formatObject.textDecoration).toLowerCase() == "underline";
			if (formatObject.textIndent != null)
				f.indent = parseNumber(formatObject.textIndent);
			if (formatObject.marginLeft != null)
				f.leftMargin = parseNumber(formatObject.marginLeft);
			if (formatObject.marginRight != null)
				f.rightMargin = parseNumber(formatObject.marginRight);
			return f;
		}
	}
}
