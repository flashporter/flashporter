// flash.text.TextFormat written in AS3: a value holder; null means "not set" (Flash).
package flash.text
{
	public class TextFormat
	{
		public var font:String;
		public var size:Object;
		public var color:Object;
		public var bold:Object;
		public var italic:Object;
		public var underline:Object;
		public var url:String;
		public var target:String;
		public var align:String;
		public var leftMargin:Object;
		public var rightMargin:Object;
		public var indent:Object;
		public var leading:Object;
		public var letterSpacing:Object;
		public var kerning:Object;
		public var blockIndent:Object;
		public var bullet:Object;
		public var tabStops:Array;
		public var display:String = "block";

		public function TextFormat(font:String = null, size:Object = null, color:Object = null, bold:Object = null, italic:Object = null,
			underline:Object = null, url:String = null, target:String = null, align:String = null, leftMargin:Object = null,
			rightMargin:Object = null, indent:Object = null, leading:Object = null)
		{
			this.font = font;
			this.size = size;
			this.color = color;
			this.bold = bold;
			this.italic = italic;
			this.underline = underline;
			this.url = url;
			this.target = target;
			this.align = align;
			this.leftMargin = leftMargin;
			this.rightMargin = rightMargin;
			this.indent = indent;
			this.leading = leading;
		}

		// a text field keeps whole numbers, a half goes to the even one (Flash Player 32, T_TextFormatWhole: 12.7 was drawn as 12)
		private static function whole(v:Object):int
		{
			if (v is int)
				return int(v);
			var n:Number = Number(v), down:Number = Math.floor(n), part:Number = n - down;
			return int(part > 0.5 || (part == 0.5 && down % 2 != 0) ? down + 1 : down);
		}

		// the set properties of f over this one (TextField.setTextFormat / defaultTextFormat)
		public function mergeFrom(f:TextFormat):void
		{
			if (f.font != null) font = f.font;
			if (f.size != null) size = Math.max(1, whole(f.size));
			if (f.color != null) color = f.color;
			if (f.bold != null) bold = f.bold;
			if (f.italic != null) italic = f.italic;
			if (f.underline != null) underline = f.underline;
			if (f.url != null) url = f.url;
			if (f.target != null) target = f.target;
			if (f.align != null) align = f.align;
			if (f.leftMargin != null) leftMargin = whole(f.leftMargin);
			if (f.rightMargin != null) rightMargin = whole(f.rightMargin);
			if (f.indent != null) indent = whole(f.indent);
			if (f.leading != null) leading = whole(f.leading);
			if (f.letterSpacing != null) letterSpacing = f.letterSpacing;
			if (f.kerning != null) kerning = f.kerning;
			if (f.blockIndent != null) blockIndent = whole(f.blockIndent);
			if (f.bullet != null) bullet = f.bullet;
			if (f.tabStops != null) tabStops = f.tabStops;
		}

		public function copy():TextFormat
		{
			var t:TextFormat = new TextFormat();
			t.mergeFrom(this);
			t.display = display;
			return t;
		}
	}
}
