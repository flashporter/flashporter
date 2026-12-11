// A shape, placed bitmap or static text of a SWF's timeline: a Shape whose content is the picture the asset step
// drew of it (tools/swftimeline), with the shape's own test for the pointer and hitTestPoint(shapeFlag = true).
// ADAPTATION: the vector shape is a picture here; scaled far beyond the size it was placed with it blurs.
package flash.display
{
	import flash.geom.ColorTransform;
	import flash.geom.Matrix;
	import flash.geom.Point;

	public class SwfShape extends Shape
	{
		private var _c:SwfCharacter;

		public function SwfShape(c:SwfCharacter)
		{
			super();
			_c = c;
		}

		// a picture that does not change (DisplayObject.sigOf)
		override public function sigOf(h:Number):Number
		{
			return sigBase(h * 0.97 + _c.id * 2.3);
		}

		override public function contentRect():Array
		{
			var bd:BitmapData = _c.picture();
			return [_c.x, _c.y, _c.x + bd.width / _c.scale, _c.y + bd.height / _c.scale];
		}

		override public function contentBox():Boolean
		{
			var bd:BitmapData = _c.picture();
			boxL = _c.x;
			boxT = _c.y;
			boxR = _c.x + bd.width / _c.scale;
			boxB = _c.y + bd.height / _c.scale;
			return true;
		}

		override public function renderContent(target:BitmapData, m:Array, ct:Array):void
		{
			var s:Number = 1 / _c.scale;
			var mx:Matrix = new Matrix(m[0] * s, m[1] * s, m[2] * s, m[3] * s,
				m[0] * _c.x + m[2] * _c.y + m[4], m[1] * _c.x + m[3] * _c.y + m[5]);
			var plain:Boolean = ct[0] == 1 && ct[1] == 1 && ct[2] == 1 && ct[3] == 1 && ct[4] == 0 && ct[5] == 0 && ct[6] == 0 && ct[7] == 0;
			target.draw(_c.picture(), mx, plain ? null : new ColorTransform(ct[0], ct[1], ct[2], ct[3], ct[4], ct[5], ct[6], ct[7]),
				drawBlend(), null, true);
		}

		override public function pixelContent():Boolean
		{
			return false;
		}

		override public function contentRecordable(target:BitmapData, m:Array, ct:Array):Boolean
		{
			return false;
		}

		override public function contentCacheKey():int
		{
			return -1;
		}

		// is the stage point on a painted pixel
		private function painted(x:Number, y:Number):Boolean
		{
			var at:Point = globalToLocal(new Point(x, y));
			var bd:BitmapData = _c.picture();
			var px:int = Math.floor((at.x - _c.x) * _c.scale);
			var py:int = Math.floor((at.y - _c.y) * _c.scale);
			return px >= 0 && py >= 0 && px < bd.width && py < bd.height && (bd.getPixel32(px, py) >>> 24) != 0;
		}

		override public function hitTestPoint(x:Number, y:Number, shapeFlag:Boolean = false):Boolean
		{
			return shapeFlag ? painted(x, y) : super.hitTestPoint(x, y);
		}

		// the pointer is on a shape where it is painted (Flash picks by the shape, not by its box)
		override public function mouseHitTest(x:Number, y:Number):Boolean
		{
			return painted(x, y);
		}
	}
}
