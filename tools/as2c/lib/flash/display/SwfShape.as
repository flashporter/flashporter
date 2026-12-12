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
			var bd:BitmapData = _c.kind == SwfCharacter.TILED ? null : _c.picture();
			return [_c.x, _c.y, _c.x + (bd == null ? _c.width : bd.width) / _c.scale, _c.y + (bd == null ? _c.height : bd.height) / _c.scale];
		}

		override public function contentBox():Boolean
		{
			var bd:BitmapData = _c.kind == SwfCharacter.TILED ? null : _c.picture();
			boxL = _c.x;
			boxT = _c.y;
			boxR = _c.x + (bd == null ? _c.width : bd.width) / _c.scale;
			boxB = _c.y + (bd == null ? _c.height : bd.height) / _c.scale;
			return true;
		}

		override public function renderContent(target:BitmapData, m:Array, ct:Array):void
		{
			var s:Number = 1 / _c.scale;
			var mx:Matrix = new Matrix(m[0] * s, m[1] * s, m[2] * s, m[3] * s,
				m[0] * _c.x + m[2] * _c.y + m[4], m[1] * _c.x + m[3] * _c.y + m[5]);
			var plain:Boolean = ct[0] == 1 && ct[1] == 1 && ct[2] == 1 && ct[3] == 1 && ct[4] == 0 && ct[5] == 0 && ct[6] == 0 && ct[7] == 0;
			var color:ColorTransform = plain ? null : new ColorTransform(ct[0], ct[1], ct[2], ct[3], ct[4], ct[5], ct[6], ct[7]);
			if (_c.kind != SwfCharacter.TILED) {
				target.draw(_c.picture(), mx, color, drawBlend(), null, true);
				return;
			}
			// Reject in destination space before loading. Project both axes so
			// that rotations and negative scales keep all visible corners.
			var ox:Number = mx.tx, oy:Number = mx.ty;
			var index:int = 0;
			for (var row:int = 0; row < _c.height; row += 256) {
				var rowHeight:int = Math.min(256, _c.height - row);
				for (var col:int = 0; col < _c.width; col += 256) {
					var w:int = Math.min(256, _c.width - col);
					var h:int = rowHeight;
					var left:int = col, top:int = row;
					if (_c.regions != null) {
						var extent:int = _c.regions[index * 2 + 1];
						if (extent == 0) {
							index++;
							continue;
						}
						var offset:int = _c.regions[index * 2];
						left += offset >> 8;
						top += offset & 255;
						w = extent & 511;
						h = extent >> 9;
					}
					var tx:Number = ox + left * mx.a + top * mx.c;
					var ty:Number = oy + left * mx.b + top * mx.d;
					var cx:Number = tx + (w * mx.a + h * mx.c) * 0.5;
					var cy:Number = ty + (w * mx.b + h * mx.d) * 0.5;
					var rx:Number = (w * Math.abs(mx.a) + h * Math.abs(mx.c)) * 0.5;
					var ry:Number = (w * Math.abs(mx.b) + h * Math.abs(mx.d)) * 0.5;
					if (cx + rx > 0 && cy + ry > 0 && cx - rx < target.width && cy - ry < target.height) {
						mx.tx = tx;
						mx.ty = ty;
						target.draw(_c.tile(index), mx, color, drawBlend(), null, true);
					}
					index++;
				}
			}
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
			// A collapsed ancestor has no painted area. Inverting it would send
			// every point to one pixel, trapping collision resolution in a loop.
			// Compose axis-aligned placements without allocating two Points per test.
			var sx:Number = 1, sy:Number = 1, tx:Number = 0, ty:Number = 0;
			var rotated:Boolean = false;
			for (var p:DisplayObject = this; p != null; p = p._parent) {
				if (p.scaleX == 0 || p.scaleY == 0)
					return false;
				if (p.rotation != 0)
					rotated = true;
				sx *= p.scaleX;
				sy *= p.scaleY;
				tx = tx * p.scaleX + p.x;
				ty = ty * p.scaleY + p.y;
			}
			if (rotated) {
				var at:Point = globalToLocal(new Point(x, y));
				x = at.x;
				y = at.y;
			} else {
				x = (x - tx) / sx;
				y = (y - ty) / sy;
			}
			var px:int = Math.floor((x - _c.x) * _c.scale);
			var py:int = Math.floor((y - _c.y) * _c.scale);
			if (_c.kind == SwfCharacter.TILED) {
				if (px < 0 || py < 0 || px >= _c.width || py >= _c.height)
					return false;
				var tileIndex:int = (py >> 8) * ((_c.width + 255) >> 8) + (px >> 8);
				var stride:int = Math.min(256, _c.width - (px & ~255));
				px &= 255;
				py &= 255;
				if (_c.regions != null) {
					var offset:int = _c.regions[tileIndex * 2];
					var extent:int = _c.regions[tileIndex * 2 + 1];
					px -= offset >> 8;
					py -= offset & 255;
					stride = extent & 511;
					if (px < 0 || py < 0 || px >= (extent & 511) || py >= (extent >> 9))
						return false;
				}
				return _c.tileHit(tileIndex, px, py, stride);
			}
			var bd:BitmapData = _c.picture();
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
