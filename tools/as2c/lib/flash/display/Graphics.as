// flash.display.Graphics written in AS3 (tools/as2c/lib): the drawing commands are kept as paths and
// drawn when the display list (or BitmapData.draw) draws the object: fills with the even-odd rule, or drawPath's
// "nonZero" (scan lines through pixel centres), solid / linear / radial gradient / bitmap fills, lines of the
// given thickness. Curves are flattened into as many segments as their bend needs (pieces).
// ADAPTATION: no anti-aliasing; joints and caps are square (a translucent or painted line's: an octagon); a bitmap fill repeats.
package flash.display
{
	import flash.geom.Matrix;
	import flash.geom.Rectangle;

	public final class Graphics
	{
		// one path: [fill, line, points]; fill / line: null or a style Array; points: [x0, y0, x1, y1, ...]
		// in subpaths split by NaN pairs; a NaN pair in front of the first one: filled with the non-zero rule
		private var _paths:Array = [];
		private var _fill:Array;      // ["solid", color, alpha] | ["linear"|"radial", colors, alphas, ratios, m(6), spread, focal, linearRGB] | ["bitmap", bd, m(6), repeat, smooth]
		private var _line:Array;      // [thickness, color, alpha]
		private var _points:Array = [];
		// inside a fill the line changed: the lines before, [line, first point, end] each (indexes of _points), and where the line of
		// now began (-1: the line did not change). The fill goes on over the change, as in Flash (T_LineStyleInFill)
		private var _runs:Array;
		private var _runFrom:int = -1;
		private var _freePaths:Array;
		private var _freePoints:Array;
		private var _x:Number = 0;
		private var _y:Number = 0;
		private var _nonZero:Boolean = false; // the rule of the path being made (drawPath's winding)
		private var _version:int = 0; // counts every change (DisplayObject.drawContent's cache)
		private static var _made:int = 0;
		internal var lookId:int = ++_made; // which drawing it is: another one can have been changed as often (DisplayObject.sigOf, T_KeptPicture)
		internal var holder:DisplayObject; // whose drawing it is, once it was measured (DisplayObject.shownLook)
		private static var _scratchPts:Array = [];
		private static const IDENTITY:Array = [1, 0, 0, 1, 0, 0];
		private static const SOLID:Array = ["solid", 0, 1];
		private var _maskPaths:Array; // drawnPaths, made at _maskVersion
		private var _maskVersion:int = -1;
		private static var _clearFill:Array = ["solid", 0, 1];
		private static var _clearLine:Array = [0, 0, 0, _clearFill]; // strokePolygon: a translucent line as one painted with its colour
		private static var _scratchRect:Rectangle = new Rectangle();

		// the content as a number: changes when a path is added or changed, and when a bitmap fill's
		// pixels change (DisplayObject.drawContent keeps the rasterized shape while this stays the same)
		public function contentKey():int
		{
			var k:int = DisplayObject.asMask ? ~_version : _version;
			for (var p:int = 0; p < _paths.length; p++) {
				var fill:Array = _paths[p][0];
				if (fill != null && fill[0] == "bitmap")
					k = k * 31 + NativePicture.gen(fill[1]);
				var paint:Array = paintOf(_paths[p][1]);
				if (paint != null && paint[0] == "bitmap")
					k = k * 31 + NativePicture.gen(paint[1]);
			}
			if (_fill != null && _fill[0] == "bitmap")
				k = k * 31 + NativePicture.gen(_fill[1]);
			return k;
		}

		// the gradient or bitmap a line is painted with: a fourth item of the line, a fill as _fill's; null: its own colour
		private static function paintOf(line:Array):Array
		{
			return line != null && line.length > 3 ? line[3] : null;
		}

		// is anything drawn (DisplayObject.pixelContent)?
		public function hasPaths():Boolean
		{
			return _paths.length > 0 || _points.length > 0;
		}

		public function clear():void
		{
			_version++;
			if (_paths.length > 0) {
				if (_freePaths == null)
					_freePaths = [];
				if (_freePoints == null)
					_freePoints = [];
				for (var i:int = 0; i < _paths.length; i++) {
					var p:Array = _paths[i];
					var pts:Array = p[2];
					pts.length = 0;
					_freePoints.push(pts);
					p[0] = null;
					p[1] = null;
					p[2] = null;
					_freePaths.push(p);
				}
				_paths.length = 0;
			}
			_fill = null;
			_line = null;
			_runs = null;
			_runFrom = -1;
			_points.length = 0;
			_nonZero = false;
			_x = _y = 0;
		}

		private function takePath():Array
		{
			return _freePaths != null && _freePaths.length > 0
				? _freePaths.pop() : [null, null, null];
		}

		private function takePoints():Array
		{
			var pts:Array = _freePoints != null && _freePoints.length > 0
				? _freePoints.pop() : [];
			pts.length = 0;
			return pts;
		}

		// the line changes inside a fill: the lines so far are kept for flush
		private function lineChanges():void
		{
			if (_line != null) {
				if (_runs == null)
					_runs = [];
				_runs.push([_line, _runFrom < 0 ? 0 : _runFrom, _points.length]);
			}
			_runFrom = _points.length - 2; // from where the pen is
		}

		private function flush():void
		{
			if (_runFrom >= 0) {
				lineChanges();
				var runs:Array = _runs;
				var now:Array = _line;
				_runs = null;
				_runFrom = -1;
				_line = null;
				var all:Array = _points;
				var ahead:int = _nonZero && all.length > 2 ? 2 : 0; // flush puts the rule's NaN pair in front
				flush(); // the fill without a line
				for (var r:int = 0; runs != null && r < runs.length; r++) {
					var run:Array = runs[r];
					if (run[2] - run[1] <= 2)
						continue;
					var part:Array = takePoints();
					for (var k:int = run[1]; k < run[2]; k++)
						part.push(all[k + ahead]);
					var stroke:Array = takePath();
					stroke[0] = null;
					stroke[1] = run[0];
					stroke[2] = part;
					_paths.push(stroke);
				}
				_line = now;
				return;
			}
			if (_points.length > 2) {
				if (_nonZero)
					_points.unshift(NaN, NaN);
				var entry:Array = takePath();
				entry[0] = _fill;
				entry[1] = _line;
				entry[2] = _points;
				_paths.push(entry);
				_points = takePoints();
			} else if (_points.length > 0) {
				_points.length = 0;
			}
			_nonZero = false;
		}

		private function start():void
		{
			if (_points.length == 0)
				_points.push(_x, _y);
		}

		public function beginFill(color:uint, alpha:Number = 1):void
		{
			_version++;
			flush();
			_fill = ["solid", color & 0xFFFFFF, alpha];
		}

		public function beginGradientFill(type:String, colors:Array, alphas:Array, ratios:Array, matrix:Matrix = null,
			spreadMethod:String = "pad", interpolationMethod:String = "rgb", focalPointRatio:Number = 0):void
		{
			_version++;
			flush();
			_fill = gradient(type, colors, alphas, ratios, matrix, spreadMethod, interpolationMethod, focalPointRatio);
		}

		// the fill of a gradient, with copies of the lists as they are now. alphas or ratios left out: opaque, evenly spread
		private static function gradient(type:String, colors:Array, alphas:Array, ratios:Array, matrix:Matrix, spreadMethod:String,
			interpolationMethod:String, focalPointRatio:Number):Array
		{
			if (type != GradientType.LINEAR && type != GradientType.RADIAL)
				throw new ArgumentError("Error #2008: Parameter type must be one of the accepted values.", 2008);
			if (colors == null)
				throw new TypeError("Error #2007: Parameter colors must be non-null.", 2007);
			var n:int = colors.length;
			if (alphas != null)
				n = Math.min(n, alphas.length);
			if (ratios != null)
				n = Math.min(n, ratios.length);
			var c:Array = [], a:Array = [], r:Array = [];
			for (var i:int = 0; i < n; i++) {
				c.push(uint(colors[i]) & 0xFFFFFF);
				a.push(alphas == null ? 1 : Math.max(0, Math.min(1, Number(alphas[i]))));
				r.push(ratios == null ? (n > 1 ? int(i * 255 / (n - 1)) : 255) : Math.max(0, Math.min(255, Number(ratios[i]))));
			}
			var m:Array = matrix == null ? [1, 0, 0, 1, 0, 0] : [matrix.a, matrix.b, matrix.c, matrix.d, matrix.tx, matrix.ty];
			var spread:int = spreadMethod == SpreadMethod.REFLECT ? 1 : spreadMethod == SpreadMethod.REPEAT ? 2 : 0;
			// at the edge itself (1) the circle's rays have no length on one side: just inside it
			var focal:Number = isNaN(focalPointRatio) ? 0 : Math.max(-0.998, Math.min(0.998, focalPointRatio));
			return [type, c, a, r, m, spread, focal, interpolationMethod == InterpolationMethod.LINEAR_RGB];
		}

		public function beginBitmapFill(bitmap:BitmapData, matrix:Matrix = null, repeat:Boolean = true, smooth:Boolean = false):void
		{
			_version++;
			flush();
			_fill = ["bitmap", bitmap, matrix == null ? [1, 0, 0, 1, 0, 0] : [matrix.a, matrix.b, matrix.c, matrix.d, matrix.tx, matrix.ty], repeat, smooth];
			GraphicsRaster.face(_fill);
		}

		public function endFill():void
		{
			_version++;
			if (_points.length > 0 && (_points[0] != _x || _points[1] != _y))
				_points.push(_x, _y);
			flush();
			_fill = null;
		}

		public function lineStyle(thickness:Number = NaN, color:uint = 0, alpha:Number = 1, pixelHinting:Boolean = false, scaleMode:String = "normal",
			caps:String = null, joints:String = null, miterLimit:Number = 3):void
		{
			_version++;
			if (_fill != null && _points.length > 0)
				lineChanges();
			else
				flush();
			_line = isNaN(thickness) ? null : [Math.max(1, thickness), color & 0xFFFFFF, alpha, null, strokeEdge(thickness)];
		}

		public function lineGradientStyle(type:String, colors:Array, alphas:Array, ratios:Array, matrix:Matrix = null,
			spreadMethod:String = "pad", interpolationMethod:String = "rgb", focalPointRatio:Number = 0):void
		{
			_version++;
			if (_fill != null && _points.length > 0)
				lineChanges();
			else
				flush();
			if (_line != null)
				_line = [_line[0], 0, 1, gradient(type, colors, alphas, ratios, matrix, spreadMethod, interpolationMethod, focalPointRatio), _line[4]];
		}

		// (Flash Player 10) the line of the last lineStyle is painted with a bitmap
		public function lineBitmapStyle(bitmap:BitmapData, matrix:Matrix = null, repeat:Boolean = true, smooth:Boolean = false):void
		{
			_version++;
			if (_fill != null && _points.length > 0)
				lineChanges();
			else
				flush();
			if (bitmap == null)
				throw new TypeError("Error #2007: Parameter bitmap must be non-null.", 2007);
			if (_line != null)
				_line = [_line[0], 0, 1, ["bitmap", bitmap, matrix == null ? [1, 0, 0, 1, 0, 0] :
					[matrix.a, matrix.b, matrix.c, matrix.d, matrix.tx, matrix.ty], repeat, smooth], _line[4]];
		}

		public function moveTo(x:Number, y:Number):void
		{
			_version++;
			if (_points.length > 0)
				_points.push(NaN, NaN);
			_x = x;
			_y = y;
			_points.push(x, y);
		}

		public function lineTo(x:Number, y:Number):void
		{
			_version++;
			start();
			_points.push(x, y);
			_x = x;
			_y = y;
		}

		// into how many straight pieces a curve goes. It was 8 for each: a rounded corner of 4 pixels had 8 edges that nobody sees, a
		// quarter of a circle of 200 pixels eight corners that everybody sees. (bx, by): the second difference of its points; a piece is
		// at most BEND beside the curve: `part` of that, divided by the pieces' square. ADAPTATION: in the drawing's own units, since
		// its place on the stage is not known yet; enlarged ten times it is a pixel off. The rule is the one of NanoVG's and plutovg's
		// curves (a tolerance instead of a number), not their code
		private static const BEND:Number = 0.1;
		private static function pieces(bx:Number, by:Number, part:Number):int
		{
			var n:Number = Math.ceil(Math.sqrt(Math.sqrt(bx * bx + by * by) * part / BEND));
			return n >= 24 ? 24 : n > 2 ? int(n) : 2; // (no number: 2)
		}


		public function curveTo(controlX:Number, controlY:Number, anchorX:Number, anchorY:Number):void
		{
			_version++;
			curve(controlX, controlY, anchorX, anchorY);
		}

		private function curve(controlX:Number, controlY:Number, anchorX:Number, anchorY:Number):void
		{
			start();
			var x0:Number = _x, y0:Number = _y;
			var n:int = pieces(x0 - 2 * controlX + anchorX, y0 - 2 * controlY + anchorY, 0.25);
			for (var i:int = 1; i <= n; i++) {
				var t:Number = i / n, u:Number = 1 - t;
				_points.push(u * u * x0 + 2 * u * t * controlX + t * t * anchorX, u * u * y0 + 2 * u * t * controlY + t * t * anchorY);
			}
			_x = anchorX;
			_y = anchorY;
		}

		public function cubicCurveTo(c1x:Number, c1y:Number, c2x:Number, c2y:Number, ax:Number, ay:Number):void
		{
			_version++;
			start();
			var x0:Number = _x, y0:Number = _y;
			var n:int = Math.max(pieces(x0 - 2 * c1x + c2x, y0 - 2 * c1y + c2y, 0.75), pieces(c1x - 2 * c2x + ax, c1y - 2 * c2y + ay, 0.75));
			for (var i:int = 1; i <= n; i++) {
				var t:Number = i / n, u:Number = 1 - t;
				_points.push(u * u * u * x0 + 3 * u * u * t * c1x + 3 * u * t * t * c2x + t * t * t * ax,
					u * u * u * y0 + 3 * u * u * t * c1y + 3 * u * t * t * c2y + t * t * t * ay);
			}
			_x = ax;
			_y = ay;
		}

		public function drawRect(x:Number, y:Number, width:Number, height:Number):void
		{
			_version++;
			moveTo(x, y);
			lineTo(x + width, y);
			lineTo(x + width, y + height);
			lineTo(x, y + height);
			lineTo(x, y);
		}

		public function drawRoundRect(x:Number, y:Number, width:Number, height:Number, ellipseWidth:Number, ellipseHeight:Number = NaN):void
		{
			_version++;
			if (isNaN(ellipseHeight))
				ellipseHeight = ellipseWidth;
			var rx:Number = Math.min(width / 2, ellipseWidth / 2), ry:Number = Math.min(height / 2, ellipseHeight / 2);
			if (rx <= 0 || ry <= 0) {
				drawRect(x, y, width, height);
				return;
			}
			roundCorners(x, y, x + width, y + height, rx, ry, rx, ry, rx, ry, rx, ry);
		}

		// each corner with a radius of its own. The path and the two numbers below are OpenFL's (openfl.display.Graphics, MIT,
		// docs/OPENFL_LICENSE.txt); they are those of mx.utils.GraphicsUtil too
		public function drawRoundRectComplex(x:Number, y:Number, width:Number, height:Number, topLeftRadius:Number, topRightRadius:Number,
			bottomLeftRadius:Number, bottomRightRadius:Number):void
		{
			_version++;
			if (width <= 0 || height <= 0)
				return;
			var most:Number = 2 * Math.min(width, height);
			var tl:Number = Math.min(topLeftRadius, most), tr:Number = Math.min(topRightRadius, most);
			var bl:Number = Math.min(bottomLeftRadius, most), br:Number = Math.min(bottomRightRadius, most);
			roundCorners(x, y, x + width, y + height, tl, tl, tr, tr, bl, bl, br, br);
		}

		// a corner is two curves that meet at 45 degrees, as in Flash: one curve alone lies up to 6 % of the radius outside the circle
		private static const CORNER_ANCHOR:Number = 1 - Math.SQRT1_2;       // 1 - sin 45
		private static const CORNER_CONTROL:Number = 2 - Math.SQRT2;        // 1 - tan 22.5

		private function roundCorners(l:Number, t:Number, r:Number, b:Number, tlx:Number, tly:Number, trx:Number, try_:Number,
			blx:Number, bly:Number, brx:Number, bry:Number):void
		{
			var a:Number = CORNER_ANCHOR, c:Number = CORNER_CONTROL;
			moveTo(r, b - bry);
			curve(r, b - bry * c, r - brx * a, b - bry * a);
			curve(r - brx * c, b, r - brx, b);
			lineTo(l + blx, b);
			curve(l + blx * c, b, l + blx * a, b - bly * a);
			curve(l, b - bly * c, l, b - bly);
			lineTo(l, t + tly);
			curve(l, t + tly * c, l + tlx * a, t + tly * a);
			curve(l + tlx * c, t, l + tlx, t);
			lineTo(r - trx, t);
			curve(r - trx * c, t, r - trx * a, t + try_ * a);
			curve(r, t + try_ * c, r, t + try_);
			lineTo(r, b - bry);
		}

		public function drawCircle(x:Number, y:Number, radius:Number):void
		{
			_version++;
			drawEllipse(x - radius, y - radius, radius * 2, radius * 2);
		}

		public function drawEllipse(x:Number, y:Number, width:Number, height:Number):void
		{
			_version++;
			var cx:Number = x + width / 2, cy:Number = y + height / 2, rx:Number = width / 2, ry:Number = height / 2;
			var n:int = Math.max(16, Math.min(64, int((rx + ry) / 2)));
			moveTo(cx + rx, cy);
			for (var i:int = 1; i <= n; i++) {
				var a:Number = i * 2 * Math.PI / n;
				lineTo(cx + rx * Math.cos(a), cy + ry * Math.sin(a));
			}
		}

		// flash.display.GraphicsPathCommand: a path as commands and the numbers they take. winding "nonZero": a part that a
		// subpath goes round twice in the same direction stays filled, one it goes round both ways is a hole ("evenOdd":
		// every second one is a hole). The rule is of a whole path here: a drawPath with another one starts a new path
		public function drawPath(commands:Vector.<int>, data:Vector.<Number>, winding:String = "evenOdd"):void
		{
			if (commands == null || data == null)
				return;
			var nonZero:Boolean = winding == GraphicsPathWinding.NON_ZERO;
			if (nonZero != _nonZero) {
				if (_points.length > 0)
					flush();
				_nonZero = nonZero;
			}
			var i:int = 0, d:int = 0;
			while (i < commands.length) {
				var command:int = commands[i++];
				if (command == GraphicsPathCommand.MOVE_TO) {
					moveTo(data[d], data[d + 1]);
					d += 2;
				} else if (command == GraphicsPathCommand.LINE_TO) {
					lineTo(data[d], data[d + 1]);
					d += 2;
				} else if (command == GraphicsPathCommand.CURVE_TO) {
					curveTo(data[d], data[d + 1], data[d + 2], data[d + 3]);
					d += 4;
				} else if (command == GraphicsPathCommand.WIDE_MOVE_TO) {
					// a WIDE_* command has four numbers: x and y as 32-bit fixed, then the real x and y
					moveTo(data[d + 2], data[d + 3]);
					d += 4;
				} else if (command == GraphicsPathCommand.WIDE_LINE_TO) {
					lineTo(data[d + 2], data[d + 3]);
					d += 4;
				} else if (command == GraphicsPathCommand.CUBIC_CURVE_TO) {
					// (Flash Player 11): six numbers; left unread, every later point was off
					cubicCurveTo(data[d], data[d + 1], data[d + 2], data[d + 3], data[d + 4], data[d + 5]);
					d += 6;
				}
			}
		}

		// triangles, each a closed path of its own (so two that overlap do not cut each other out),
		// filled with the current fill and outlined with the current line. With uvtData and a bitmap fill,
		// each triangle maps its corners' u, v (0..1 across the bitmap) to its corners on screen.
		// ADAPTATION: the t of uvtData (perspective) is read but not used: a triangle's texture is affine.
		public function drawTriangles(vertices:Vector.<Number>, indices:Vector.<int> = null, uvtData:Vector.<Number> = null,
			culling:String = "none"):void
		{
			if (vertices == null)
				return;
			_version++;
			flush();
			var count:int = indices != null ? indices.length : int(vertices.length / 2);
			var stride:int = 0;
			if (uvtData != null && vertices.length >= 2) {
				var corners:int = int(vertices.length / 2);
				stride = uvtData.length >= corners * 3 ? 3 : uvtData.length >= corners * 2 ? 2 : 0;
			}
			var bitmap:Boolean = _fill != null && _fill[0] == "bitmap";
			for (var t:int = 0; t + 2 < count; t += 3) {
				var i0:int = indices != null ? indices[t] : t;
				var i1:int = indices != null ? indices[t + 1] : t + 1;
				var i2:int = indices != null ? indices[t + 2] : t + 2;
				if (i0 < 0 || i1 < 0 || i2 < 0 || (i0 * 2 + 1) >= vertices.length || (i1 * 2 + 1) >= vertices.length ||
					(i2 * 2 + 1) >= vertices.length)
					continue;
				var x0:Number = vertices[i0 * 2], y0:Number = vertices[i0 * 2 + 1];
				var x1:Number = vertices[i1 * 2], y1:Number = vertices[i1 * 2 + 1];
				var x2:Number = vertices[i2 * 2], y2:Number = vertices[i2 * 2 + 1];
				// positive = clockwise on screen (y grows downward)
				var cross:Number = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0);
				if ((culling == "positive" && cross > 0) || (culling == "negative" && cross < 0))
					continue;
				var fill:Array = _fill;
				if (bitmap && stride > 0)
					fill = uvFill(_fill, uvtData, stride, i0, i1, i2, x0, y0, x1, y1, x2, y2);
				var entry:Array = takePath();
				var pts:Array = takePoints();
				pts.push(x0, y0, x1, y1, x2, y2, x0, y0);
				entry[0] = fill;
				entry[1] = _line;
				entry[2] = pts;
				_paths.push(entry);
			}
		}

		// a bitmap fill whose matrix takes the triangle's u, v corners (in bitmap pixels) to its screen corners
		private static function uvFill(fill:Array, uvt:Vector.<Number>, stride:int, i0:int, i1:int, i2:int,
			x0:Number, y0:Number, x1:Number, y1:Number, x2:Number, y2:Number):Array
		{
			var bd:BitmapData = fill[1];
			var w:Number = bd.width, h:Number = bd.height;
			if (i0 * stride + 1 >= uvt.length || i1 * stride + 1 >= uvt.length || i2 * stride + 1 >= uvt.length)
				return fill;
			var u0:Number = uvt[i0 * stride] * w, v0:Number = uvt[i0 * stride + 1] * h;
			var u1:Number = uvt[i1 * stride] * w, v1:Number = uvt[i1 * stride + 1] * h;
			var u2:Number = uvt[i2 * stride] * w, v2:Number = uvt[i2 * stride + 1] * h;
			var du1x:Number = u1 - u0, du1y:Number = v1 - v0, du2x:Number = u2 - u0, du2y:Number = v2 - v0;
			var det:Number = du1x * du2y - du2x * du1y;
			if (det == 0 || isNaN(det))
				return fill;
			var dq1x:Number = x1 - x0, dq1y:Number = y1 - y0, dq2x:Number = x2 - x0, dq2y:Number = y2 - y0;
			var a:Number = (dq1x * du2y - dq2x * du1y) / det;
			var c:Number = (dq2x * du1x - dq1x * du2x) / det;
			var b:Number = (dq1y * du2y - dq2y * du1y) / det;
			var d:Number = (dq2y * du1x - dq1y * du2x) / det;
			return ["bitmap", bd, [a, b, c, d, x0 - a * u0 - c * v0, y0 - b * u0 - d * v0], fill[3], fill[4]];
		}

		// fills, strokes and paths in one call (the items of a GraphicsPath drawing)
		public function drawGraphicsData(graphicsData:Vector.<IGraphicsData>):void
		{
			if (graphicsData == null)
				return;
			for (var i:int = 0; i < graphicsData.length; i++) {
				var item:Object = graphicsData[i];
				if (item is GraphicsSolidFill) {
					var fill:GraphicsSolidFill = item as GraphicsSolidFill;
					beginFill(fill.color, fill.alpha);
				} else if (item is GraphicsBitmapFill) {
					var bitmapFill:GraphicsBitmapFill = item as GraphicsBitmapFill;
					beginBitmapFill(bitmapFill.bitmapData, bitmapFill.matrix, bitmapFill.repeat, bitmapFill.smooth);
				} else if (item is GraphicsGradientFill) {
					var g:GraphicsGradientFill = item as GraphicsGradientFill;
					beginGradientFill(g.type, g.colors, g.alphas, g.ratios, g.matrix, g.spreadMethod, g.interpolationMethod, g.focalPointRatio);
				} else if (item is GraphicsEndFill) {
					endFill();
				} else if (item is GraphicsStroke) {
					var stroke:GraphicsStroke = item as GraphicsStroke;
					var color:uint = 0, alpha:Number = 1;
					if (stroke.fill is GraphicsSolidFill) {
						color = (stroke.fill as GraphicsSolidFill).color;
						alpha = (stroke.fill as GraphicsSolidFill).alpha;
					}
					lineStyle(stroke.thickness, color, alpha, stroke.pixelHinting, stroke.scaleMode,
					          stroke.caps, stroke.joints, stroke.miterLimit);
					if (stroke.fill is GraphicsGradientFill) {
						var lg:GraphicsGradientFill = stroke.fill as GraphicsGradientFill;
						lineGradientStyle(lg.type, lg.colors, lg.alphas, lg.ratios, lg.matrix, lg.spreadMethod, lg.interpolationMethod,
						                  lg.focalPointRatio);
					} else if (stroke.fill is GraphicsBitmapFill) {
						var lb:GraphicsBitmapFill = stroke.fill as GraphicsBitmapFill;
						lineBitmapStyle(lb.bitmapData, lb.matrix, lb.repeat, lb.smooth);
					}
				} else if (item is GraphicsPath) {
					var path:GraphicsPath = item as GraphicsPath;
					drawPath(path.commands, path.data, path.winding);
				} else if (item is GraphicsTrianglePath) {
					var tri:GraphicsTrianglePath = item as GraphicsTrianglePath;
					drawTriangles(tri.vertices, tri.indices, tri.uvtData, tri.culling);
				}
			}
		}

		public function copyFrom(source:Graphics):void
		{
			if (source == this)
				return;

			clear();                 // recycles target arrays and bumps _version
			source.flush();

			for (var i:int = 0; i < source._paths.length; i++) {
				var p:Array = source._paths[i];
				var srcPts:Array = p[2];
				var pts:Array = takePoints();
				for (var j:int = 0; j < srcPts.length; j++)
					pts.push(srcPts[j]);

				var entry:Array = takePath();
				entry[0] = p[0];
				entry[1] = p[1];
				entry[2] = pts;
				_paths.push(entry);
			}
		}

		// ---- scale9Grid: this drawing with its points moved so that an object scaled by sx, sy shows the four corners outside the
		// grid at their own size (DisplayObject.sliced). Kept until the drawing, the grid or the scale changes ----
		private var _sliced:Graphics;
		private var _slicedKey:Array;

		internal function slicedFor(grid:Rectangle, sx:Number, sy:Number):Graphics
		{
			var b:Array = boundsShared(); // (flushes: _paths is all of it)
			if (b == null || !(b[2] > b[0]) || !(b[3] > b[1]))
				return this;
			var key:Array = _slicedKey;
			if (key != null && key[0] == contentKey() && key[1] == sx && key[2] == sy && key[3] == grid.x && key[4] == grid.y &&
				key[5] == grid.width && key[6] == grid.height)
				return _sliced;
			var l:Number = b[0], t:Number = b[1], w:Number = b[2] - l, h:Number = b[3] - t;
			if (_sliced == null)
				_sliced = new Graphics();
			_sliced.copyFrom(this);
			_slicedKey = [contentKey(), sx, sy, grid.x, grid.y, grid.width, grid.height];
			for (var p:int = 0; p < _sliced._paths.length; p++) {
				var pts:Array = _sliced._paths[p][2];
				for (var i:int = 0; i + 1 < pts.length; i += 2) {
					var px:Number = pts[i], py:Number = pts[i + 1];
					if (px != px)
						continue; // between two subpaths
					pts[i] = l + slicedPosition(px - l, grid.x - l, grid.width, w, sx) / Math.abs(sx);
					pts[i + 1] = t + slicedPosition(py - t, grid.y - t, grid.height, h, sy) / Math.abs(sy);
				}
			}
			return _sliced;
		}

		// where a place of a line of `size` lies when the line is scaled and only its middle part stretches; the two ends shrink
		// together when there is no room for them (OpenFL's CairoGraphics.toScale9Position, MIT, docs/OPENFL_LICENSE.txt)
		private static function slicedPosition(pos:Number, start:Number, middle:Number, size:Number, scale:Number):Number
		{
			var end:Number = size - middle - start;
			var center:Number = size * Math.abs(scale) - start - end;
			var shrink:Number = center < 0 ? (start + end + center) / (start + end) : 1;
			if (pos <= start)
				return pos * shrink;
			if (pos >= start + middle)
				return center < 0 ? (pos - middle) * shrink : center + pos - middle;
			return center < 0 ? start * shrink : start + center * (pos - start) / middle;
		}

		// ---- for DisplayObject -----------------------------------------------------------------------
		// the bounds, kept until the next change (_version): a display object's width / height asks every frame
		private var _boundsVersion:int = -1;
		private var _boundsKept:Array;
		// the rectangle when all that is drawn is one filled upright one (DisplayObject.solidRect), else null
		public function solidRect():Array
		{
			flush();
			if (_paths.length != 1 || _paths[0][0] == null) // (asMask: what it is filled with does not count, nor its line)
				return null;
			var p:Array = _paths[0][2], n:int = p.length;
			if (n == 10 && p[8] == p[0] && p[9] == p[1])
				n = 8;
			if (n != 8 || !((p[0] == p[6] && p[2] == p[4] && p[1] == p[3] && p[5] == p[7]) || (p[0] == p[2] && p[4] == p[6] && p[1] == p[7] && p[3] == p[5])))
				return null;
			return [Math.min(p[0], p[4]), Math.min(p[1], p[5]), Math.max(p[0], p[4]), Math.max(p[1], p[5])];
		}

		public function bounds():Array
		{
			var b:Array = boundsShared();
			return b == null ? null : b.slice();
		}

		// Flash's getBounds, width and height take half the thickness on each side, the thickness rounded to a whole number first, half to
		// even, whatever the joints (after OpenFL's Graphics.lineStyle, MIT, docs/OPENFL_LICENSE.txt)
		private static function strokeEdge(thickness:Number):Number
		{
			var whole:Number = Math.floor(thickness + 0.5);
			if (whole - thickness == 0.5 && whole % 2 != 0)
				whole--;
			return Math.max(0, whole) / 2;
		}

		// DisplayObject sets it while the game asks for bounds: they are Flash's numbers then (strokeEdge), not what the lines cover
		public static var asked:Boolean = false;
		private var _askedVersion:int = -1;
		private var _askedKept:Array;

		// the kept bounds themselves: read them, never change them
		public function boundsShared():Array
		{
			flush();
			if (asked) {
				if (_askedVersion != _version) {
					_askedKept = boundsNow(_askedKept);
					_askedVersion = _version;
				}
				return _askedKept;
			}
			if (_boundsVersion != _version) {
				_boundsKept = boundsNow(_boundsKept);
				_boundsVersion = _version;
			}
			return _boundsKept;
		}

		private function boundsNow(kept:Array):Array
		{
			var b:Array = null;
			for (var p:int = 0; p < _paths.length; p++) {
				var pts:Array = _paths[p][2];
				var half:Number = _paths[p][1] == null ? 0 : asked ? _paths[p][1][4] : _paths[p][1][0] / 2;
				for (var i:int = 0; i + 1 < pts.length; i += 2) {
					if (isNaN(pts[i]))
						continue;
					if (b == null) {
						b = kept != null ? kept : [0, 0, 0, 0];
						b[0] = pts[i] - half;
						b[1] = pts[i + 1] - half;
						b[2] = pts[i] + half;
						b[3] = pts[i + 1] + half;
					} else {
						b[0] = Math.min(b[0], pts[i] - half);
						b[1] = Math.min(b[1], pts[i + 1] - half);
						b[2] = Math.max(b[2], pts[i] + half);
						b[3] = Math.max(b[3], pts[i + 1] + half);
					}
				}
			}
			return b;
		}

		// Geometric hit test in this Graphics object's local coordinate space without allocating.
		public function hitTestLocal(lx:Number, ly:Number):Boolean
		{
			flush();
			var b:Array = boundsShared();
			if (b == null || lx < b[0] || lx >= b[2] || ly < b[1] || ly >= b[3])
				return false;
			for (var p:int = 0; p < _paths.length; p++) {
				var path:Array = _paths[p];
				var pts:Array = path[2];
				if (path[0] != null) {
					var inside:Boolean = false;
					var nonZero:Boolean = isNaN(pts[0]);
					var turns:int = 0;
					var i:int = 0;
					while (i + 1 < pts.length) {
						if (isNaN(pts[i])) {
							i += 2;
							continue;
						}
						var start:int = i;
						while (i + 1 < pts.length && !isNaN(pts[i]))
							i += 2;
						var end:int = i;
						if (end - start >= 6) {
							for (var j:int = start; j < end; j += 2) {
								var ax:Number = pts[j];
								var ay:Number = pts[j + 1];
								var nj:int = j + 2 < end ? j + 2 : start;
								var bx:Number = pts[nj];
								var by:Number = pts[nj + 1];
								if ((ay > ly) != (by > ly) && lx < ax + (ly - ay) * (bx - ax) / (by - ay)) {
									inside = !inside;
									turns += by > ay ? 1 : -1;
								}
							}
						}
					}
					if (nonZero ? turns != 0 : inside)
						return true;
				}
				if (path[1] != null) {
					var half:Number = path[1][0] * 0.5;
					var r2:Number = half * half;
					for (var k:int = 0; k + 3 < pts.length; k += 2) {
						if (isNaN(pts[k]) || isNaN(pts[k + 2]))
							continue;
						var sx:Number = pts[k];
						var sy:Number = pts[k + 1];
						var dx:Number = pts[k + 2] - sx;
						var dy:Number = pts[k + 3] - sy;
						var len2:Number = dx * dx + dy * dy;
						var px:Number = lx - sx;
						var py:Number = ly - sy;
						var t:Number = len2 > 0 ? (px * dx + py * dy) / len2 : 0;
						if (t < 0)
							t = 0;
						else if (t > 1)
							t = 1;
						var cx:Number = px - t * dx;
						var cy:Number = py - t * dy;
						if (cx * cx + cy * cy <= r2)
							return true;
					}
				}
			}
			return false;
		}

		// the most rectangles filled with a bitmap (flash/raster.c bitmap_rect) before one layer kept for all is cheaper
		private static const PICTURES:int = 16;

		// the most rectangles the strokes of one drawing may be before a layer (one picture) is cheaper
		private static const STROKE_RUNS:int = 512;

		// what is drawn of it: all of it, or for a mask its fills, each of them solid (DisplayObject.asMask)
		private function drawnPaths():Array
		{
			if (!DisplayObject.asMask)
				return _paths;
			if (_maskPaths == null || _maskVersion != _version) {
				_maskPaths = [];
				for (var p:int = 0; p < _paths.length; p++)
					if (_paths[p][0] != null)
						_maskPaths.push([SOLID, null, _paths[p][2]]);
				_maskVersion = _version;
			}
			return _maskPaths;
		}

		// a box as part of a mask (Bitmap)
		public static function boxOnto(target:BitmapData, w:Number, h:Number, m:Matrix):void
		{
			GraphicsRaster.fillPolygon(target, [m.tx, m.ty, m.a * w + m.tx, m.b * w + m.ty, m.a * w + m.c * h + m.tx, m.b * w + m.d * h + m.ty,
				m.c * h + m.tx, m.d * h + m.ty], SOLID, IDENTITY, [1, 1, 1, 1, 0, 0, 0, 0]);
		}

		// a whole 3D scene (every path a triangle of a bitmap fill) drawn on the GPU at once; false: nothing is drawn
		public function trianglesOn(target:BitmapData, m:Array, ct:Array):Boolean
		{
			flush();
			return GraphicsRaster.triangles(target, drawnPaths(), m, ct);
		}

		// every path as triangles of the GPU, whatever its shape (flash/raster_polygons.h); false: nothing is drawn
		public function polygonsOn(target:BitmapData, m:Array, ct:Array, most:int):Boolean
		{
			flush();
			return GraphicsRaster.polygons(target, drawnPaths(), m, ct, most);
		}

		// does the GPU draw every path by itself into target (flash/raster.c GraphicsRaster_recordable: target
		// recorded, fills that are an opaque colour or a gradient along one axis over one rectangle, and opaque
		// strokes, which are rectangles too: strokeRuns)? Then render() goes straight into target, with no layer
		// of its own (DisplayObject.drawContent)
		public function recordableOn(target:BitmapData, m:Array, ct:Array):Boolean
		{
			flush();
			var paths:Array = drawnPaths();
			if (paths.length == 0)
				return false;
			var runs:int = 0;
			for (var p:int = 0; p < paths.length; p++) {
				var path:Array = paths[p];
				// (a stroke of alpha 0 draws nothing. The black between two days of Every day the same dream has one: its
				// 1024 x 768 pixels were filled on the CPU at every frame, 44 ms in Azahar, 2026-12-22)
				if (paintOf(path[1]) != null)
					return false; // a line painted with a gradient or a bitmap: the CPU's scan lines (paintStroke)
				var stroke:uint = path[1] != null ? argb(path[1][1], path[1][2], ct) >>> 24 : 0;
				if (stroke != 0) {
					if (!NativePicture.recorded(target) || stroke != 255)
						return false; // a translucent stroke: pixel by pixel on the CPU
					var s:Array = path[2];
					for (var k:int = 0; k + 3 < s.length; k += 2) {
						if (isNaN(s[k]) || isNaN(s[k + 2]))
							continue;
						var ex:Number = s[k + 2] - s[k], ey:Number = s[k + 3] - s[k + 1];
						runs += Math.min(Math.abs(m[0] * ex + m[2] * ey), Math.abs(m[1] * ex + m[3] * ey)) + 1;
					}
					if (runs > STROKE_RUNS)
						return false;
				}
				if (path[0] == null)
					continue;
				if (paths.length > PICTURES && path[0][0] == "bitmap" && path[2].length > 8)
					return false;
				var pts:Array = _scratchPts;
				pts.length = 0;
				for (var i:int = 0; i + 1 < path[2].length; i += 2) {
					var x:Number = path[2][i], y:Number = path[2][i + 1];
					if (isNaN(x))
						pts.push(NaN, NaN);
					else
						pts.push(m[0] * x + m[2] * y + m[4], m[1] * x + m[3] * y + m[5]);
				}
				if (!GraphicsRaster.recordable(target, pts, path[0], m, ct))
					return false;
			}
			return true;
		}

		public function render(target:BitmapData, m:Array, ct:Array):void
		{
			flush();
			var paths:Array = drawnPaths();
			var pts:Array = _scratchPts;
			for (var p:int = 0; p < paths.length; p++) {
				var path:Array = paths[p];
				pts.length = 0;
				for (var i:int = 0; i + 1 < path[2].length; i += 2) {
					var x:Number = path[2][i], y:Number = path[2][i + 1];
					if (isNaN(x))
						pts.push(NaN, NaN);
					else
						pts.push(m[0] * x + m[2] * y + m[4], m[1] * x + m[3] * y + m[5]);
				}
				if (path[0] != null)
					fillPolygon(target, pts, path[0], m, ct);
				if (paintOf(path[1]) != null)
					paintStroke(target, pts, path[1], Math.sqrt(Math.abs(m[0] * m[3] - m[1] * m[2])), m, ct);
				else if (path[1] != null)
					strokePolygon(target, pts, path[1], Math.sqrt(Math.abs(m[0] * m[3] - m[1] * m[2])), ct);
			}
		}

		private static function argb(rgb:uint, alpha:Number, ct:Array):uint
		{
			var r:int = Math.max(0, Math.min(255, ((rgb >> 16) & 255) * ct[0] + ct[4]));
			var g:int = Math.max(0, Math.min(255, ((rgb >> 8) & 255) * ct[1] + ct[5]));
			var b:int = Math.max(0, Math.min(255, (rgb & 255) * ct[2] + ct[6]));
			var a:int = Math.max(0, Math.min(255, Math.round(alpha * 255) * ct[3] + ct[7]));
			return (uint(a) << 24) | (r << 16) | (g << 8) | b;
		}

		private static function plot(target:BitmapData, x:int, y:int, c:uint):void
		{
			if (x < 0 || y < 0 || x >= target.width || y >= target.height)
				return;
			var a:uint = c >>> 24;
			if (a == 0)
				return;
			if (a == 255) {
				target.setPixel32(x, y, c);
				return;
			}
			var d:uint = target.getPixel32(x, y);
			var sa:Number = a / 255, da:Number = (d >>> 24) / 255;
			var oa:Number = sa + da * (1 - sa);
			var r:int = Math.round((((c >> 16) & 255) * sa + ((d >> 16) & 255) * da * (1 - sa)) / oa);
			var g:int = Math.round((((c >> 8) & 255) * sa + ((d >> 8) & 255) * da * (1 - sa)) / oa);
			var b:int = Math.round(((c & 255) * sa + (d & 255) * da * (1 - sa)) / oa);
			target.setPixel32(x, y, (uint(Math.round(oa * 255)) << 24) | (r << 16) | (g << 8) | b);
		}

		// the fill of one path: flash/raster.c (GraphicsRaster_fillPolygon), the scan-line fill with the same
		// colours and blending as Graphics written in AS3 (solid, linear / radial gradient, bitmap fill)
		private static function fillPolygon(target:BitmapData, pts:Array, fill:Array, m:Array, ct:Array):void
		{
			GraphicsRaster.fillPolygon(target, pts, fill, m, ct);
		}

		// An opaque segment: the pixels of the loop in strokePolygon (a w x w square at every step of the
		// Bresenham line), written as one rectangle for each run of steps along the longer axis. A fillRect is
		// recorded by the GPU and a setPixel32 is not: a canvas with lines in it stayed on the CPU
		// (T_StrokePixels).
		private static function strokeRuns(target:BitmapData, x0:int, y0:int, x1:int, y1:int, w:int, c:uint):void
		{
			if (x0 == x1 || y0 == y1) {
				// upright or level: one run. The loop below took a step a pixel (Naya's Quest's grid: 10 lines of 240
				// pixels a frame, with the slanted ones a tenth of its frame in Azahar, 2026-12-17)
				_scratchRect.x = Math.min(x0, x1) - (w >> 1);
				_scratchRect.y = Math.min(y0, y1) - (w >> 1);
				_scratchRect.width = Math.abs(x1 - x0) + w;
				_scratchRect.height = Math.abs(y1 - y0) + w;
				target.fillRect(_scratchRect, c);
				return;
			}
			var dx:int = Math.abs(x1 - x0), dy:int = -Math.abs(y1 - y0);
			var sx:int = x0 < x1 ? 1 : -1, sy:int = y0 < y1 ? 1 : -1;
			var err:int = dx + dy;
			var flat:Boolean = dx >= -dy;
			var fromX:int = x0, fromY:int = y0;
			while (true) {
				var lastX:int = x0, lastY:int = y0;
				var end:Boolean = x0 == x1 && y0 == y1;
				if (!end) {
					var e2:int = 2 * err;
					if (e2 >= dy) { err += dy; x0 += sx; }
					if (e2 <= dx) { err += dx; y0 += sy; }
				}
				if (end || (flat ? y0 != lastY : x0 != lastX)) {
					_scratchRect.x = Math.min(fromX, lastX) - (w >> 1);
					_scratchRect.y = Math.min(fromY, lastY) - (w >> 1);
					_scratchRect.width = Math.abs(lastX - fromX) + w;
					_scratchRect.height = Math.abs(lastY - fromY) + w;
					target.fillRect(_scratchRect, c);
					if (end)
						break;
					fromX = x0;
					fromY = y0;
				}
			}
		}

		// a line painted with a gradient or a bitmap: a box around each segment and an eight-cornered dot at each end of one,
		// all turning the same way and filled together (non-zero), so a translucent line is not darker where they meet
		private static function paintStroke(target:BitmapData, pts:Array, line:Array, scale:Number, m:Array, ct:Array):void
		{
			var half:Number = Math.max(1, line[0] * scale) / 2;
			var cut:Number = half * (Math.SQRT2 - 1);
			var out:Array = [NaN, NaN];
			for (var i:int = 0; i + 1 < pts.length; i += 2) {
				var x:Number = pts[i], y:Number = pts[i + 1];
				if (isNaN(x))
					continue;
				out.push(x - cut, y - half, x + cut, y - half, x + half, y - cut, x + half, y + cut,
					x + cut, y + half, x - cut, y + half, x - half, y + cut, x - half, y - cut, NaN, NaN);
				if (i + 3 >= pts.length || isNaN(pts[i + 2]))
					continue;
				var dx:Number = pts[i + 2] - x, dy:Number = pts[i + 3] - y;
				var len:Number = Math.sqrt(dx * dx + dy * dy);
				if (!(len > 0))
					continue;
				var nx:Number = dy / len * half, ny:Number = -dx / len * half;
				out.push(x + nx, y + ny, x + dx + nx, y + dy + ny, x + dx - nx, y + dy - ny, x - nx, y - ny, NaN, NaN);
			}
			fillPolygon(target, out, line[3], m, ct);
		}

		private static function strokePolygon(target:BitmapData, pts:Array, line:Array, scale:Number, ct:Array):void
		{
			var c:uint = argb(line[1], line[2], ct);
			if ((c >>> 24) == 0)
				return; // an invisible line (lineStyle(0, 0, 0) in Level Up!): plot draws nothing anyway
			var w:int = Math.max(1, Math.round(line[0] * scale));
			if (w > 1 && (c >>> 24) != 255) {
				// its outline filled once. A square of w x w pixels was put at every step along it, one over the other: w times the
				// work and an alpha of 0.2 looked like a solid colour (T_ClearLine)
				_clearFill[1] = line[1];
				_clearFill[2] = line[2];
				_clearLine[0] = line[0];
				paintStroke(target, pts, _clearLine, scale, IDENTITY, ct);
				return;
			}
			for (var i:int = 0; i + 3 < pts.length; i += 2) {
				if (isNaN(pts[i]) || isNaN(pts[i + 2]))
					continue;
				var x0:int = Math.floor(pts[i]), y0:int = Math.floor(pts[i + 1]);
				var x1:int = Math.floor(pts[i + 2]), y1:int = Math.floor(pts[i + 3]);
				var dx:int = Math.abs(x1 - x0), dy:int = -Math.abs(y1 - y0);
				var sx:int = x0 < x1 ? 1 : -1, sy:int = y0 < y1 ? 1 : -1;
				var err:int = dx + dy;
				if ((c >>> 24) == 255) {
					if (w != 1 || !GraphicsRaster.strokeLine(target, x0, y0, x1, y1, c))
						strokeRuns(target, x0, y0, x1, y1, w, c);
					continue;
				}
				while (true) { // one pixel wide
					plot(target, x0, y0, c);
					if (x0 == x1 && y0 == y1)
						break;
					var e2:int = 2 * err;
					if (e2 >= dy) { err += dy; x0 += sx; }
					if (e2 <= dx) { err += dx; y0 += sy; }
				}
			}
		}
	}
}
