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

		// TileTexels.folds, including shear: no direction of the picture stretches
		// beyond one screen pixel for the chosen reduction.
		private static function distant(target:BitmapData, m:Matrix, limit:Number):Boolean
		{
			// The stage shrinks when presented. An intermediate render target
			// has its own pixel grid, even when the stage is shown at half size.
			// Only a recorded surface is eligible for the GPU's reduction.
			var scale:Number = GraphicsRaster.shownScale();
			if (target != DisplayObject.layerTarget) {
				if (scale <= 0 || scale >= 1 || !NativePicture.recorded(target))
					return false;
				scale = 1;
			}
			var s:Number = scale * scale;
			var x:Number = limit - (m.a * m.a + m.b * m.b) * s;
			var y:Number = limit - (m.c * m.c + m.d * m.d) * s;
			var dot:Number = (m.a * m.c + m.b * m.d) * s;
			return scale > 0 && x >= 0 && y >= 0 && dot * dot <= x * y;
		}

		public function SwfShape(c:SwfCharacter)
		{
			super();
			_c = c;
		}

		// SwfClip.again: this object, which waits for its depth, shows another picture from now on
		public function become(c:SwfCharacter):void
		{
			_c = c;
			dropPictures();
		}

		// a picture that does not change (DisplayObject.sigOf)
		override public function sigOf(h:Number):Number
		{
			return sigBase(h * 0.97 + _c.id * 2.3);
		}

		override public function contentRect():Array
		{
			var bd:BitmapData = _c.kind == SwfCharacter.TILED ? null : _c.picture();
			GraphicsRaster.measured(bd);
			return [_c.x, _c.y, _c.x + (bd == null ? _c.width : bd.width) / _c.scale, _c.y + (bd == null ? _c.height : bd.height) / _c.scale];
		}

		override public function contentBox():Boolean
		{
			var bd:BitmapData = _c.kind == SwfCharacter.TILED ? null : _c.picture();
			GraphicsRaster.measured(bd);
			boxL = _c.x;
			boxT = _c.y;
			boxR = _c.x + (bd == null ? _c.width : bd.width) / _c.scale;
			boxB = _c.y + (bd == null ? _c.height : bd.height) / _c.scale;
			return true;
		}

		override public function solidRect():Array
		{
			return _c.form == SwfCharacter.FORM_SHAPE || _c.form == SwfCharacter.FORM_AREA || _c.form == SwfCharacter.FORM_HIT ? _c.solidRect() : null;
		}

		override public function renderContent(target:BitmapData, m:Matrix, ct:ColorTransform):void
		{
			if (_c.form == SwfCharacter.FORM_HIT && !asMask)
				return;
			var s:Number = 1 / _c.scale;
			var mx:Matrix = DisplayObject._scratchMx;
			mx.a = m.a * s;
			mx.b = m.b * s;
			mx.c = m.c * s;
			mx.d = m.d * s;
			mx.tx = m.a * _c.x + m.c * _c.y + m.tx;
			mx.ty = m.b * _c.x + m.d * _c.y + m.ty;
			if (_c.kind != SwfCharacter.TILED) {
				if (_c.width > 0 && _c.height > 0) {
					var cx0:Number = mx.tx + (_c.width * mx.a + _c.height * mx.c) * 0.5;
					var cy0:Number = mx.ty + (_c.width * mx.b + _c.height * mx.d) * 0.5;
					var rx0:Number = (_c.width * Math.abs(mx.a) + _c.height * Math.abs(mx.c)) * 0.5;
					var ry0:Number = (_c.width * Math.abs(mx.b) + _c.height * Math.abs(mx.d)) * 0.5;
					if (cx0 + rx0 <= 0 || cy0 + ry0 <= 0 || cx0 - rx0 >= target.width || cy0 - ry0 >= target.height)
						return;
				}
				if (_c.halfSize && !asMask && (ct == null || ct.alphaOffset == 0) && distant(target, mx, 0.25)) {
					var reduced:BitmapData = _c.halfPicture();
					if (reduced != null && reduced.width == Math.ceil(_c.width / 2) && reduced.height == Math.ceil(_c.height / 2)) {
						target.draw(reduced, new Matrix(mx.a * 2, mx.b * 2, mx.c * 2, mx.d * 2, mx.tx, mx.ty), ct, drawBlend(), null, true);
						return;
					}
				}
				target.draw(_c.picture(), mx, ct, drawBlend(), null, true);
				return;
			}
			// ADAPTATION: use one prefiltered picture only for a distant recorded draw.
			// Loading over a hundred pages and reducing them all in the first frame
			// stalled Waterlollies for 944 ms (Azahar, 64 MB, 2026-12-26).
			if (_c.quarter && !asMask && (ct == null || ct.alphaOffset == 0) && distant(target, mx, 0.0625)) {
				var cxFar:Number = mx.tx + (_c.width * mx.a + _c.height * mx.c) * 0.5;
				var cyFar:Number = mx.ty + (_c.width * mx.b + _c.height * mx.d) * 0.5;
				var rxFar:Number = (_c.width * Math.abs(mx.a) + _c.height * Math.abs(mx.c)) * 0.5;
				var ryFar:Number = (_c.width * Math.abs(mx.b) + _c.height * Math.abs(mx.d)) * 0.5;
				if (cxFar + rxFar <= 0 || cyFar + ryFar <= 0 || cxFar - rxFar >= target.width || cyFar - ryFar >= target.height)
					return;
				if (_c.halfSize && distant(target, mx, 0.015625)) {
					var eighth:BitmapData = _c.halfPicture();
					if (eighth != null && eighth.width == Math.ceil(_c.width / 8) && eighth.height == Math.ceil(_c.height / 8)) {
						target.draw(eighth, new Matrix(mx.a * 8, mx.b * 8, mx.c * 8, mx.d * 8, mx.tx, mx.ty), ct, drawBlend(), null, true);
						return;
					}
				}
				var small:BitmapData = _c.picture();
				if (small != null && small.width == Math.ceil(_c.width / 4) && small.height == Math.ceil(_c.height / 4)) {
					target.draw(small, new Matrix(mx.a * 4, mx.b * 4, mx.c * 4, mx.d * 4, mx.tx, mx.ty), ct, drawBlend(), null, true);
					return;
				}
			}
			// The intermediate grid has its own tile indices, dimensions and cache.
			var grid:SwfCharacter = _c;
			if (_c.halfTiles && !asMask && (ct == null || ct.alphaOffset == 0) && distant(target, mx, 0.25)) {
				grid = _c.halfGrid();
				mx.a *= 2;
				mx.b *= 2;
				mx.c *= 2;
				mx.d *= 2;
			}
			// Reject in destination space before loading. Project both axes so
			// that rotations and negative scales keep all visible corners.
			var ox:Number = mx.tx, oy:Number = mx.ty;
			if (mx.b == 0 && mx.c == 0 && mx.a != 0 && mx.d != 0) {
				var sx0:Number = -ox / mx.a, sx1:Number = (target.width - ox) / mx.a;
				var sy0:Number = -oy / mx.d, sy1:Number = (target.height - oy) / mx.d;
				var minX:int = Math.max(0, Math.floor(sx0 < sx1 ? sx0 : sx1));
				var maxX:int = Math.min(grid.width, Math.ceil(sx0 > sx1 ? sx0 : sx1));
				var minY:int = Math.max(0, Math.floor(sy0 < sy1 ? sy0 : sy1));
				var maxY:int = Math.min(grid.height, Math.ceil(sy0 > sy1 ? sy0 : sy1));
				if (maxX <= minX || maxY <= minY)
					return;
				var colStart:int = (minX >> 8) << 8, colEnd:int = ((maxX - 1) >> 8) << 8;
				var rowStart:int = (minY >> 8) << 8, rowEnd:int = ((maxY - 1) >> 8) << 8;
				var cols:int = (grid.width + 255) >> 8;
				if ((colEnd != colStart || rowEnd != rowStart) && NativePicture.visibleAhead())
					grid.promoteVisible(colStart >> 8, colEnd >> 8, rowStart >> 8, rowEnd >> 8, cols);
				for (var rowA:int = rowStart; rowA <= rowEnd; rowA += 256) {
					var rowOff:int = (rowA >> 8) * cols;
					for (var colA:int = colStart; colA <= colEnd; colA += 256) {
						var idxA:int = rowOff + (colA >> 8);
						var leftA:int = colA, topA:int = rowA;
						if (grid.regions != null) {
							var extA:int = grid.regions[idxA * 2 + 1];
							if (extA == 0)
								continue;
							var offA:int = grid.regions[idxA * 2];
							leftA += offA >> 8;
							topA += offA & 255;
						}
						mx.tx = ox + leftA * mx.a;
						mx.ty = oy + topA * mx.d;
						target.draw(grid.tile(idxA), mx, ct, drawBlend(), null, true);
					}
				}
				return;
			}
			var index:int = 0;
			for (var row:int = 0; row < grid.height; row += 256) {
				var rowHeight:int = Math.min(256, grid.height - row);
				for (var col:int = 0; col < grid.width; col += 256) {
					var w:int = Math.min(256, grid.width - col);
					var h:int = rowHeight;
					var left:int = col, top:int = row;
					if (grid.regions != null) {
						var extent:int = grid.regions[index * 2 + 1];
						if (extent == 0) {
							index++;
							continue;
						}
						var offset:int = grid.regions[index * 2];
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
						target.draw(grid.tile(index), mx, ct, drawBlend(), null, true);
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

		override public function hitTestLocal(lx:Number, ly:Number):Boolean
		{
			if (_c.areaWidth > 0) {
				var ax:int = Math.floor((lx - _c.x) * _c.areaScale);
				var ay:int = Math.floor((ly - _c.y) * _c.areaScale);
				if (ax < 0 || ay < 0 || ax >= _c.areaWidth || ay >= _c.areaHeight)
					return false;
				var bit:int = ay * _c.areaWidth + ax;
				return _c.areaBits == null || (int(_c.areaBits[bit >> 3]) & (1 << (bit & 7))) != 0;
			}
			var px:int = Math.floor((lx - _c.x) * _c.scale);
			var py:int = Math.floor((ly - _c.y) * _c.scale);
			if (_c.kind == SwfCharacter.TILED) {
				if (px < 0 || py < 0 || px >= _c.width || py >= _c.height)
					return false;
				var tileIndex:int = (py >> 8) * ((_c.width + 255) >> 8) + (px >> 8);
				var stride:int = Math.min(256, _c.width - (px & ~255));
				var rows:int = Math.min(256, _c.height - (py & ~255));
				px &= 255;
				py &= 255;
				if (_c.regions != null) {
					var offset:int = _c.regions[tileIndex * 2];
					var extent:int = _c.regions[tileIndex * 2 + 1];
					px -= offset >> 8;
					py -= offset & 255;
					stride = extent & 511;
					rows = extent >> 9;
					if (px < 0 || py < 0 || px >= stride || py >= rows)
						return false;
				}
				return _c.tileHit(tileIndex, px, py, stride, rows);
			}
			var bd:BitmapData = _c.picture();
			return px >= 0 && py >= 0 && px < bd.width && py < bd.height && (bd.getPixel32(px, py) >>> 24) != 0;
		}

		// is the stage point on a painted pixel
		private function painted(x:Number, y:Number):Boolean
		{
			if (!stageToLocalXY(x, y))
				return false;
			return hitTestLocal(hitLocalX, hitLocalY);
		}

		// the pointer is on a shape where it is filled (Flash picks by the shape, not by its box or its colours)
		override public function mouseHitTest(x:Number, y:Number):Boolean
		{
			return painted(x, y);
		}
	}
}
