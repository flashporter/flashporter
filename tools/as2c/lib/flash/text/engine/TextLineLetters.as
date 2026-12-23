// The letters of a TextLine (not a Flash class): the line's parts, each in its own font, size and colour.
package flash.text.engine
{
	import flash.display.BitmapData;
	import flash.display.DisplayObject;
	import flash.geom.ColorTransform;
	import flash.geom.Matrix;
	import flash.text.TextRender;

	public class TextLineLetters extends DisplayObject
	{
		private static var made:int = 0;
		private var id:int = ++made;       // (its look never changes)
		public var parts:Array = [];       // [text, ElementFormat, x, top]
		public var left:Number = 0;
		public var top:Number = 0;
		public var right:Number = 0;
		public var bottom:Number = 0;

		override public function contentRect():Array
		{
			return parts.length == 0 ? null : [left, top, right, bottom];
		}

		override public function sigOf(h:Number):Number
		{
			return sigBase(h * 0.97 + id * 1.37);
		}

		override public function renderContent(target:BitmapData, m:Matrix, ct:ColorTransform):void
		{
			if (ct == null)
				ct = new ColorTransform();
			for each (var p:Array in parts) {
				var f:ElementFormat = p[1];
				TextRender.drawText(target, f.fontDescription.fontName, f.fontSize, p[0], p[2], p[3], f.color, m.a, m.b, m.c, m.d, m.tx, m.ty,
					ct.redMultiplier, ct.greenMultiplier, ct.blueMultiplier, ct.alphaMultiplier * f.alpha, ct.redOffset, ct.greenOffset, ct.blueOffset,
					ct.alphaOffset);
			}
		}
	}
}
