// flash.display.DisplayObject written in AS3 (tools/as2c/lib). Rules from the Flash Player
// documentation:
// * the transform of an object is scale, then rotation (degrees, kept in -180..180), then x / y;
//   localToGlobal / globalToLocal go through every parent's transform;
// * width / height are the bounds of the content in the parent's space (with the object's own
//   transform); setting width / height changes scaleX / scaleY;
// * name is "instance<N>" (N counts every display object made);
// * ENTER_FRAME (and EXIT_FRAME, FRAME_CONSTRUCTED, RENDER, ACTIVATE, DEACTIVATE) is a broadcast
//   event: every display object with such a listener gets it, on the display list or not
//   (broadcast(), called by Stage.enterFrame), in the order the objects got their first listener;
// * stage is set while the object is under a Stage, root is then its ancestor just below the stage.
// Matrices are arrays [a, b, c, d, tx, ty] (as flash.geom.Matrix): x' = a*x + c*y + tx,
// y' = b*x + d*y + ty.
package flash.display
{
	import flash.events.Event;
	import flash.events.EventDispatcher;
	import flash.filters.BitmapFilter;
	import flash.geom.Point;
	import flash.utils.Dictionary;
	import flash.geom.ColorTransform;
	import flash.geom.Matrix;
	import flash.geom.Rectangle;
	import flash.geom.Transform;

	public class DisplayObject extends EventDispatcher
	{
		private static var _instances:int = 0;

		public var name:String;
		public var x:Number = 0;
		public var y:Number = 0;
		public var scaleX:Number = 1;
		public var scaleY:Number = 1;
		public var alpha:Number = 1;
		public var visible:Boolean = true;
		public var cacheAsBitmap:Boolean = false;
		// mask / scrollRect clip what the object draws (renderClipped; before 2026-11-22 both were kept and
		// never used: nothing was clipped, and the mask object was drawn as well)
		private var _mask:DisplayObject;
		private var _maskOwner:DisplayObject;
		public function get mask():DisplayObject { return _mask; }
		public function set mask(value:DisplayObject):void
		{
			if (_mask != null && _mask._maskOwner == this)
				_mask._maskOwner = null;
			_mask = value;
			if (value != null)
				value._maskOwner = this;
		}
		private var _maskLayer:Boolean = false;
		// a mask layer of a SWF's timeline (SwfClip, clipDepth): Flash never draws it, also in a frame where nothing
		// lies in its range (it masks nothing then, and was drawn like any shape: GROW CUBE's black slab)
		public function setMaskLayer():void { _maskLayer = true; }
		public function isMaskObject():Boolean
		{
			return _maskLayer || (_maskOwner != null && _maskOwner._mask == this);
		}
		internal var _parent:DisplayObjectContainer;
		private var _rotation:Number = 0;
		private var _rotCos:Number = 1;
		private var _rotSin:Number = 0;
		private var _skew:Boolean = false;
		private var _ma:Number = 1;
		private var _mb:Number = 0;
		private var _mc:Number = 0;
		private var _md:Number = 1;

		// A number that stands for what the object and its children look like, for a clip that is drawn as one picture
		// while nothing changes (SwfClip.draw): sigOf mixes the object's place, scale, rotation, alpha, colour and what it
		// shows into h. Only objects that are known to be pictures take part: anything else (text, bitmaps, vector
		// drawing, a mask, a filter, a scroll rectangle, another blend mode) sets sigBad, and then the clip is drawn as
		// it is. A number that is not the same as before says "changed" (NaN too).
		public static var sigBad:Boolean = false;

		public function sigOf(h:Number):Number
		{
			sigBad = true;
			return h;
		}

		// (Numbers, not ints: int(x * 32) is a modulo of a double on the console, a fifth of a frame for 800 clips)
		public function sigBase(h:Number):Number
		{
			var selfFilter:Boolean = _ignoreSelfFilter == this;
			if (scrollRect != null || (filters.length > 0 && !selfFilter) || (blendMode != "normal" && blendMode != "layer") ||
					(_mask != null && _mask._parent != _parent)) {
				sigBad = true;
				return h;
			}
			if (_mask != null) {
				// a mask layer of the same parent (a timeline's clipDepth): what the mask looks like decides what shows
				h = _mask.sigOf(h);
				if (sigBad)
					return h;
			}
			if (selfFilter) {
				h = h * 0.97 + scaleX * 37.1 + scaleY * 41.3 + _rotation * 0.57;
			} else {
				h = h * 0.97 + x * 1.31 + y * 1.73 + scaleX * 37.1 + scaleY * 41.3 + _rotation * 0.57 + alpha * 53.9;
			}
			if (_skew)
				h = h * 0.97 + _ma * 7.1 + _mb * 11.3 + _mc * 13.7 + _md * 17.9;
			if (!selfFilter && _ct != null) {
				for (var i:int = 0; i < 8; i++)
					h = h * 0.97 + _ct[i] * (3.1 + i);
			}
			return h;
		}

		// SwfClip: an object of the timeline that comes back; its placement sets its place, scale and rotation
		public function asNew():void
		{
			alpha = 1;
			_ct = null;
			visible = true;
			blendMode = "normal";
			scrollRect = null;
			cacheAsBitmap = false;
			mask = null;
			if (filters.length > 0)
				filters = [];
			_clipBd = null;
			_clipMade = NaN;
			_filterBd = null;
			_filterKey = NaN;
		}

		// The document class: Flash makes it a child of the stage before its constructor runs (`stage`
		// works inside the constructor, no ADDED_TO_STAGE for it). The platform sets this just before
		// `new DocumentClass()`; the first display object made then is taken.
		public static var adoptingStage:DisplayObjectContainer;
		// the document class: only its object is taken (a display object its constructor makes before
		// super(), Snailiad's Preloader background, is not the document)
		public static var adoptingClass:Class;

		public function DisplayObject()
		{
			_instances++;
			name = "instance" + _instances;
			if (adoptingStage != null && !(this is Stage) && (adoptingClass == null || this is adoptingClass)) {
				var s:DisplayObjectContainer = adoptingStage;
				adoptingStage = null;
				name = "root1";
				s.adoptDocument(this);
			}
		}

		// the SWF's LoaderInfo (every display object of the program shares it)
		private static var _swfInfo:LoaderInfo;

		// the LoaderInfo of the Loader that loaded this object (Loader.finish); others share the SWF's
		// (audit OT-03, 2026-11-25: content.loaderInfo was the SWF's, not contentLoaderInfo)
		public var loadedBy:LoaderInfo;

		public function get loaderInfo():LoaderInfo
		{
			if (loadedBy != null)
				return loadedBy;
			if (_swfInfo == null)
				_swfInfo = new LoaderInfo();
			return _swfInfo;
		}

		// the objects with a listener of a broadcast event, by event type
		private static var _broadcast:Object = {};
		// those whose listeners of that type are all weak (useWeakReference), held weakly: the list kept
		// them alive (audit OT-01, 2026-11-25), Flash Player does not
		private static var _broadcastWeak:Object = {};

		public static function isBroadcast(type:String):Boolean
		{
			return type == "enterFrame" || type == "exitFrame" || type == "frameConstructed" || type == "render"
				|| type == "activate" || type == "deactivate";
		}

		override public function addEventListener(type:String, listener:Function, useCapture:Boolean = false, priority:int = 0, useWeakReference:Boolean = false):void
		{
			super.addEventListener(type, listener, useCapture, priority, useWeakReference);
			if (!isBroadcast(type))
				return;
			updateBroadcast(type);
		}

		override public function removeEventListener(type:String, listener:Function, useCapture:Boolean = false):void
		{
			super.removeEventListener(type, listener, useCapture);
			if (!isBroadcast(type))
				return;
			updateBroadcast(type);
		}

		// the strong list holds objects with at least one strong listener; the weak Dictionary those with only weak ones
		private function updateBroadcast(type:String):void
		{
			var list:Array = _broadcast[type];
			if (list == null) {
				list = [];
				_broadcast[type] = list;
			}
			var weak:Dictionary = _broadcastWeak[type];
			var at:int = list.indexOf(this);
			if (hasStrongListener(type)) {
				if (at < 0)
					list.push(this);
				if (weak != null)
					delete weak[this];
			} else if (hasEventListener(type)) {
				if (at >= 0)
					list.splice(at, 1);
				if (weak == null) {
					weak = new Dictionary(true);
					_broadcastWeak[type] = weak;
				}
				weak[this] = true;
			} else {
				if (at >= 0)
					list.splice(at, 1);
				if (weak != null)
					delete weak[this];
			}
		}

		// a new event of this type to every object that listens for it (a snapshot of the list)
		public static function broadcast(type:String):void
		{
			var list:Array = _broadcast[type];
			if (list == null)
				return;
			var now:Array = list.slice();
			var weak:Dictionary = _broadcastWeak[type];
			if (weak != null)
				for (var o:* in weak)
					now.push(o);
			for (var i:int = 0; i < now.length; i++)
				if ((now[i] as DisplayObject).hasEventListener(type))
					(now[i] as DisplayObject).dispatchEvent(new Event(type));
		}

		// the pointer (mouse / touch) on the stage, set by the platform's main loop. A touch screen has
		// no pointer between touches: off the stage then (platform/flash/flash_port.c FLASH_POINTER_AWAY),
		// so a cursor the game draws at the mouse is not shown
		public static var pointerX:Number = -10000;
		public static var pointerY:Number = -10000;

		public function get mouseX():Number
		{
			return globalToLocal(new Point(pointerX, pointerY)).x;
		}

		public function get mouseY():Number
		{
			return globalToLocal(new Point(pointerX, pointerY)).y;
		}

		public var blendMode:String = "normal";
		// ADAPTATION: Flash draws a container with a blend mode as one picture and blends that. Here the pictures in
		// it (Bitmap, a timeline's shape) are each drawn with it, without a layer of the stage's size every frame:
		// the same where they do not overlap. Its Graphics drawing and texts stay "normal".
		public static var blendFromAbove:String;

		public function drawBlend():String
		{
			return blendMode != "normal" || blendFromAbove == null ? blendMode : blendFromAbove;
		}
		// ADAPTATION: a Shader as the blend mode (Pixel Bender) is not run on the console and there is
		// no blendShader getter: the value is dropped; it draws as BlendMode.NORMAL.
		public function set blendShader(value:Shader):void { blendMode = "shader"; }
		public var filters:Array = [];
		public var scrollRect:Rectangle;
		public var opaqueBackground:Object;
		public var accessibilityProperties:Object;
		public var z:Number = 0;
		public var scaleZ:Number = 1;
		public var rotationX:Number = 0;
		public var rotationY:Number = 0;
		public var rotationZ:Number = 0;
		public var scale9Grid:Rectangle;

		public function get parent():DisplayObjectContainer
		{
			return _parent;
		}

		override public function eventParent():EventDispatcher
		{
			return _parent;
		}

		public function get stage():Stage
		{
			var o:DisplayObject = this;
			while (o._parent != null)
				o = o._parent;
			return o as Stage;
		}

		public function get root():DisplayObject
		{
			if (this is Stage)
				return this;
			var o:DisplayObject = this;
			while (o._parent != null && !(o._parent is Stage))
				o = o._parent;
			return o._parent != null ? o : null;
		}

		public function get rotation():Number
		{
			return _rotation;
		}

		public function set rotation(value:Number):void
		{
			_skew = false;
			value = value % 360;
			if (value > 180)
				value -= 360;
			else if (value < -180)
				value += 360;
			_rotation = value;
			if (value == 0) {
				_rotCos = 1;
				_rotSin = 0;
			} else {
				var r:Number = value * Math.PI / 180;
				_rotCos = Math.cos(r);
				_rotSin = Math.sin(r);
			}
		}

		public function clearSkew():void
		{
			_skew = false;
		}

		public function setMatrix2x2(a:Number, b:Number, c:Number, d:Number):void
		{
			var sy:Number = Math.sqrt(c * c + d * d);
			if (a * d - b * c < 0)
				sy = -sy;
			scaleX = Math.sqrt(a * a + b * b);
			scaleY = sy;
			rotation = Math.atan2(b, a) * 180 / Math.PI;
			if (Math.abs(a * c + b * d) > 1e-4) {
				_skew = true;
				_ma = a;
				_mb = b;
				_mc = c;
				_md = d;
			}
		}

		// the transform from this object's space to its parent's (its 2x2 part: localNow)
		public function localMatrix():Array
		{
			localNow();
			return [lA, lB, lC, lD, x, y];
		}

		// concatMatrix(localMatrix(), m) in one Array, the same arithmetic; m itself when this object adds
		// nothing (at 0, 0, unscaled, unrotated). Drawing made two Arrays a child a frame (Snailiad: 166 000,
		// 100 000 of them the identity, audit 2026-11-26). The render matrices are never written to after
		// they are made, so one may be shared.
		public function matrixIn(m:Array):Array
		{
			if (!_skew && _rotation == 0) {
				if (scaleX == 1 && scaleY == 1 && x == 0 && y == 0)
					return m;
				var sx:Number = scaleX, sy:Number = scaleY;
				return [sx * m[0] + 0 * m[2], sx * m[1] + 0 * m[3], 0 * m[0] + sy * m[2], 0 * m[1] + sy * m[3],
					x * m[0] + y * m[2] + m[4], x * m[1] + y * m[3] + m[5]];
			}
			return concatMatrix(localMatrix(), m);
		}

		// Scratch buffers for renderRange/renderContent (reused per tree depth: zero per-frame allocations)
		private static var _rMPool:Array = [];
		private static var _rCTPool:Array = [];
		public static var _rDepth:int = 0;
		public static var _scratchMx:Matrix = new Matrix();
		private static var _rootMx:Matrix = new Matrix();
		private static var _scratchLmMx:Matrix = new Matrix();
		private static const IDENTITY_MX:Matrix = new Matrix(1, 0, 0, 1, 0, 0);
		private static var _scratchRect:Rectangle = new Rectangle();
		private static var _scratchPt:Point = new Point();
		public static var _gM:Array = [1, 0, 0, 1, 0, 0];
		public static var _gCT:Array = [1, 1, 1, 1, 0, 0, 0, 0];

		public static function renderScratchM(d:int):Matrix
		{
			var a:Matrix = d < _rMPool.length ? _rMPool[d] : null;
			if (a == null) {
				a = new Matrix();
				_rMPool[d] = a;
			}
			return a;
		}

		public static function renderScratchCT(d:int):ColorTransform
		{
			var a:ColorTransform = d < _rCTPool.length ? _rCTPool[d] : null;
			if (a == null) {
				a = new ColorTransform();
				_rCTPool[d] = a;
			}
			return a;
		}

		public static function matrixToArr(m:Matrix, dst:Array):Array
		{
			dst[0] = m.a; dst[1] = m.b; dst[2] = m.c; dst[3] = m.d; dst[4] = m.tx; dst[5] = m.ty;
			return dst;
		}

		public static function ctToArr(ct:ColorTransform, dst:Array):Array
		{
			if (ct == null)
				return IDENTITY_CT;
			dst[0] = ct.redMultiplier; dst[1] = ct.greenMultiplier; dst[2] = ct.blueMultiplier; dst[3] = ct.alphaMultiplier;
			dst[4] = ct.redOffset; dst[5] = ct.greenOffset; dst[6] = ct.blueOffset; dst[7] = ct.alphaOffset;
			return dst;
		}

		public function renderRoot(target:BitmapData, s:Number, ox:Number, oy:Number):void
		{
			_rootMx.a = s; _rootMx.b = 0; _rootMx.c = 0; _rootMx.d = s; _rootMx.tx = ox; _rootMx.ty = oy;
			renderTree(target, _rootMx, null);
		}

		public function matrixInTo(m:Matrix, dst:Matrix):Matrix
		{
			if (!_skew && _rotation == 0) {
				if (scaleX == 1 && scaleY == 1 && x == 0 && y == 0)
					return m;
				var sx:Number = scaleX, sy:Number = scaleY;
				dst.a = sx * m.a;
				dst.b = sx * m.b;
				dst.c = sy * m.c;
				dst.d = sy * m.d;
				dst.tx = x * m.a + y * m.c + m.tx;
				dst.ty = x * m.b + y * m.d + m.ty;
				return dst;
			}
			localNow();
			var la:Number = lA, lb:Number = lB, lc:Number = lC, ld:Number = lD;
			dst.a = la * m.a + lb * m.c;
			dst.b = la * m.b + lb * m.d;
			dst.c = lc * m.a + ld * m.c;
			dst.d = lc * m.b + ld * m.d;
			dst.tx = x * m.a + y * m.c + m.tx;
			dst.ty = x * m.b + y * m.d + m.ty;
			return dst;
		}

		// first m1, then m2
		public static function concatMatrix(m1:Array, m2:Array):Array
		{
			return [m1[0] * m2[0] + m1[1] * m2[2], m1[0] * m2[1] + m1[1] * m2[3],
				m1[2] * m2[0] + m1[3] * m2[2], m1[2] * m2[1] + m1[3] * m2[3],
				m1[4] * m2[0] + m1[5] * m2[2] + m2[4], m1[4] * m2[1] + m1[5] * m2[3] + m2[5]];
		}

		public static function invertMatrix(m:Array):Array
		{
			invertInto(m[0], m[1], m[2], m[3], m[4], m[5]);
			return [iA, iB, iC, iD, iX, iY];
		}

		// the inverse of (a, b, c, d, tx, ty) into iA..iY; a matrix with no inverse (det 0): 0, 0, 0, 0, -tx, -ty
		private static var iA:Number, iB:Number, iC:Number, iD:Number, iX:Number, iY:Number;
		private static function invertInto(a:Number, b:Number, c:Number, d:Number, tx:Number, ty:Number):void
		{
			var det:Number = a * d - b * c;
			if (det == 0) {
				iA = 0, iB = 0, iC = 0, iD = 0, iX = -tx, iY = -ty;
				return;
			}
			var na:Number = d / det;
			var nb:Number = -b / det;
			var nc:Number = -c / det;
			var nd:Number = a / det;
			iA = na, iB = nb, iC = nc, iD = nd;
			iX = -(na * tx + nc * ty);
			iY = -(nb * tx + nd * ty);
		}

		// this object's space to the space of the top of its tree (the stage when on it)
		public function concatenatedMatrix():Array
		{
			concatenatedNow();
			return [cA, cB, cC, cD, cX, cY];
		}

		// concatenatedMatrix() as six numbers in cA..cY, without Arrays (Flixel reads mouseX / mouseY every
		// frame: globalToLocal); the arithmetic of localMatrix and concatMatrix, in the same order
		private static var cA:Number, cB:Number, cC:Number, cD:Number, cX:Number, cY:Number;
		// the 2x2 part of this object's own matrix (scale, rotation or a skew matrix), the one place it is
		// worked out: localMatrix, matrixInTo, the bounds and concatenatedNow read it (audit DR1). Read lA..lD
		// before the next call that may run localNow again.
		private static var lA:Number, lB:Number, lC:Number, lD:Number;
		private function localNow():void
		{
			if (_skew) {
				lA = _ma, lB = _mb, lC = _mc, lD = _md;
				return;
			}
			if (_rotation == 0) {
				lA = scaleX, lB = 0, lC = 0, lD = scaleY;
				return;
			}
			lA = _rotCos * scaleX, lB = _rotSin * scaleX, lC = -_rotSin * scaleY, lD = _rotCos * scaleY;
		}

		private function concatenatedNow():void
		{
			localNow();
			var a:Number = lA, b:Number = lB, c:Number = lC, d:Number = lD, tx:Number = x, ty:Number = y;
			for (var p:DisplayObject = _parent; p != null; p = p._parent) {
				p.localNow();
				var na:Number = a * lA + b * lC, nb:Number = a * lB + b * lD;
				var nc:Number = c * lA + d * lC, nd:Number = c * lB + d * lD;
				var nx:Number = tx * lA + ty * lC + p.x, ny:Number = tx * lB + ty * lD + p.y;
				a = na, b = nb, c = nc, d = nd, tx = nx, ty = ny;
			}
			cA = a, cB = b, cC = c, cD = d, cX = tx, cY = ty;
		}

		public function localToGlobal(point:Point):Point
		{
			concatenatedNow();
			return new Point(cA * point.x + cC * point.y + cX, cB * point.x + cD * point.y + cY);
		}

		public function globalToLocal(point:Point):Point
		{
			concatenatedNow();
			invertInto(cA, cB, cC, cD, cX, cY);
			return new Point(iA * point.x + iC * point.y + iX, iB * point.x + iD * point.y + iY);
		}

		// the object's own content in its own space: [left, top, right, bottom], or null when it has
		// none (Bitmap: its picture; a container: nothing of its own)
		public function contentRect():Array
		{
			return null;
		}

		/* BOUNDS WITHOUT ARRAYS. Flixel reads width / height every frame (FlxGame: `_soundTray.y >
		   -_soundTray.height`); a new Array for every matrix, corner list and result made that ~20 % of
		   Kingdom's frame on the 3DS (tools/azahar/azahar_profile.py, 2026-11-23; Kingdom's hand port has no display
		   list). The matrix goes as six numbers (a, b, c, d, tx, ty), the corners into accL..accB, the
		   content's own rectangle into boxL..boxB. The arithmetic is the one of concatMatrix and of the
		   corner loop before, in the same order: the same numbers. */
		private static var accL:Number, accT:Number, accR:Number, accB:Number;
		private static var accAny:Boolean = false;
		protected static var boxL:Number, boxT:Number, boxR:Number, boxB:Number;

		// the content's own rectangle in its own space into boxL..boxB; false: it has none
		public function contentBox():Boolean
		{
			var r:Array = contentRect();
			if (r == null)
				return false;
			boxL = r[0];
			boxT = r[1];
			boxR = r[2];
			boxB = r[3];
			return true;
		}

		private static function accPoint(px:Number, py:Number):void
		{
			if (!accAny) {
				accL = px;
				accT = py;
				accR = px;
				accB = py;
				accAny = true;
			} else {
				accL = Math.min(accL, px);
				accT = Math.min(accT, py);
				accR = Math.max(accR, px);
				accB = Math.max(accB, py);
			}
		}

		// the object's own content (no children) through (a, b, c, d, tx, ty), added to the bounds
		public function addContentBounds(a:Number, b:Number, c:Number, d:Number, tx:Number, ty:Number):void
		{
			if (!contentBox())
				return;
			var l:Number = boxL, t:Number = boxT, r:Number = boxR, bo:Number = boxB;
			accPoint(a * l + c * t + tx, b * l + d * t + ty);
			accPoint(a * r + c * t + tx, b * r + d * t + ty);
			accPoint(a * l + c * bo + tx, b * l + d * bo + ty);
			accPoint(a * r + c * bo + tx, b * r + d * bo + ty);
		}

		// the content and every child through (a, b, c, d, tx, ty) (DisplayObjectContainer adds the children)
		public function addBounds(a:Number, b:Number, c:Number, d:Number, tx:Number, ty:Number):void
		{
			addContentBounds(a, b, c, d, tx, ty);
		}

		// through this object's own matrix (localMatrix), then (a, b, c, d, tx, ty): concatMatrix(localMatrix(), m)
		public function addBoundsAsChild(a:Number, b:Number, c:Number, d:Number, tx:Number, ty:Number):void
		{
			localNow();
			var la:Number = lA, lb:Number = lB, lc:Number = lC, ld:Number = lD;
			addBounds(la * a + lb * c, la * b + lb * d, lc * a + ld * c, lc * b + ld * d, x * a + y * c + tx, x * b + y * d + ty);
		}

		// the bounds through this object's own matrix only (width, height)
		private function addBoundsLocal():void
		{
			localNow();
			var la:Number = lA, lb:Number = lB, lc:Number = lC, ld:Number = lD;
			addBounds(la, lb, lc, ld, x, y);
		}

		// one measure: what was being added up around it is kept (a contentRect may measure another object)
		private static var measL:Number, measT:Number, measR:Number, measB:Number;
		private function boundsMeasure(how:int, a:Number, b:Number, c:Number, d:Number, tx:Number, ty:Number):Boolean
		{
			var sL:Number = accL, sT:Number = accT, sR:Number = accR, sB:Number = accB, sAny:Boolean = accAny;
			accAny = false;
			if (how == 0)
				addBounds(a, b, c, d, tx, ty);
			else if (how == 1)
				addContentBounds(a, b, c, d, tx, ty);
			else
				addBoundsLocal();
			var any:Boolean = accAny;
			measL = accL, measT = accT, measR = accR, measB = accB;
			accL = sL, accT = sT, accR = sR, accB = sB, accAny = sAny;
			return any;
		}

		// the bounds of the content and of every child, through m: [left, top, right, bottom] or null
		public function boundsThrough(m:Array):Array
		{
			if (!boundsMeasure(0, m[0], m[1], m[2], m[3], m[4], m[5]))
				return null;
			return [measL, measT, measR, measB];
		}

		// the bounds of the object's own content only (no children), through m
		public function contentBoundsThrough(m:Array):Array
		{
			if (!boundsMeasure(1, m[0], m[1], m[2], m[3], m[4], m[5]))
				return null;
			return [measL, measT, measR, measB];
		}

		public static function unionBounds(a:Array, b:Array):Array
		{
			if (a == null)
				return b;
			if (b == null)
				return a;
			return [Math.min(a[0], b[0]), Math.min(a[1], b[1]), Math.max(a[2], b[2]), Math.max(a[3], b[3])];
		}

		public function getBounds(targetCoordinateSpace:DisplayObject):Rectangle
		{
			// null is the object's own space, as itself (Ruffle: the object when the argument is not one). It was
			// the stage's space (code scan KS-66)
			var ok:Boolean;
			if (targetCoordinateSpace == null || targetCoordinateSpace == this) {
				ok = boundsMeasure(0, 1, 0, 0, 1, 0, 0);
			} else {
				concatenatedNow();
				var a:Number = cA, b:Number = cB, c:Number = cC, d:Number = cD, tx:Number = cX, ty:Number = cY;
				targetCoordinateSpace.concatenatedNow();
				invertInto(cA, cB, cC, cD, cX, cY);
				var ia:Number = iA, ib:Number = iB, ic:Number = iC, id:Number = iD, itx:Number = iX, ity:Number = iY;
				ok = boundsMeasure(0, a * ia + b * ic, a * ib + b * id,
					c * ia + d * ic, c * ib + d * id,
					tx * ia + ty * ic + itx, tx * ib + ty * id + ity);
			}
			if (!ok)
				return new Rectangle(0, 0, 0, 0);
			return new Rectangle(measL, measT, measR - measL, measB - measT);
		}

		public function getRect(targetCoordinateSpace:DisplayObject):Rectangle
		{
			return getBounds(targetCoordinateSpace);
		}

		public function get width():Number
		{
			return boundsMeasure(2, 0, 0, 0, 0, 0, 0) ? measR - measL : 0;
		}

		public function set width(value:Number):void
		{
			var w:Number = width;
			if (w != 0 && scaleX != 0) {
				scaleX = value / (w / scaleX);
			} else if (scaleX == 0 && !_skew && _rotation == 0 && boundsMeasure(0, 1, 0, 0, 1, 0, 0) && measR != measL) {
				// scaleX 0: the width comes from the unscaled bounds, as in Flash (Ruffle comparison RF-24); it did nothing
				scaleX = value / (measR - measL);
			}
		}

		public function get height():Number
		{
			return boundsMeasure(2, 0, 0, 0, 0, 0, 0) ? measB - measT : 0;
		}

		public function set height(value:Number):void
		{
			var h:Number = height;
			if (h != 0 && scaleY != 0) {
				scaleY = value / (h / scaleY);
			} else if (scaleY == 0 && !_skew && _rotation == 0 && boundsMeasure(0, 1, 0, 0, 1, 0, 0) && measB != measT) {
				// scaleY 0: the height comes from the unscaled bounds, as in Flash (Ruffle comparison RF-24); it did nothing
				scaleY = value / (measB - measT);
			}
		}

		protected static var hitLocalX:Number, hitLocalY:Number;

		// Transform stage coordinates into this object's local space without heap allocation.
		// Returns false when any ancestor is collapsed (zero scale or singular matrix).
		protected function stageToLocalXY(sx:Number, sy:Number):Boolean
		{
			var ax:Number = 1, ay:Number = 1, tx:Number = 0, ty:Number = 0;
			var ma:Number = 1, mb:Number = 0, mc:Number = 0, md:Number = 1, mtx:Number = 0, mty:Number = 0;
			var rotated:Boolean = false;
			for (var p:DisplayObject = this; p != null; p = p._parent) {
				if (p._skew) {
					if (p._ma * p._md - p._mb * p._mc == 0)
						return false;
					if (!rotated) {
						ma = ax; mb = 0; mc = 0; md = ay; mtx = tx; mty = ty;
						rotated = true;
					}
					var na:Number = ma * p._ma + mb * p._mc, nb:Number = ma * p._mb + mb * p._md;
					var nc:Number = mc * p._ma + md * p._mc, nd:Number = mc * p._mb + md * p._md;
					var nx:Number = mtx * p._ma + mty * p._mc + p.x, ny:Number = mtx * p._mb + mty * p._md + p.y;
					ma = na; mb = nb; mc = nc; md = nd; mtx = nx; mty = ny;
				} else {
					if (p.scaleX == 0 || p.scaleY == 0)
						return false;
					if (!rotated && p._rotation == 0) {
						ax *= p.scaleX;
						ay *= p.scaleY;
						tx = tx * p.scaleX + p.x;
						ty = ty * p.scaleY + p.y;
					} else {
						if (!rotated) {
							ma = ax; mb = 0; mc = 0; md = ay; mtx = tx; mty = ty;
							rotated = true;
						}
						p.localNow();
						var rna:Number = ma * lA + mb * lC, rnb:Number = ma * lB + mb * lD;
						var rnc:Number = mc * lA + md * lC, rnd:Number = mc * lB + md * lD;
						var rnx:Number = mtx * lA + mty * lC + p.x, rny:Number = mtx * lB + mty * lD + p.y;
						ma = rna; mb = rnb; mc = rnc; md = rnd; mtx = rnx; mty = rny;
					}
				}
			}
			if (!rotated) {
				hitLocalX = (sx - tx) / ax;
				hitLocalY = (sy - ty) / ay;
				return true;
			}
			var det:Number = ma * md - mb * mc;
			if (det == 0)
				return false;
			var dx:Number = sx - mtx;
			var dy:Number = sy - mty;
			hitLocalX = (md * dx - mc * dy) / det;
			hitLocalY = (-mb * dx + ma * dy) / det;
			return true;
		}

		protected function contentHitTest(lx:Number, ly:Number):Boolean
		{
			if (!contentBox())
				return false;
			return lx >= boxL && lx < boxR && ly >= boxT && ly < boxB;
		}

		public function hitTestLocal(lx:Number, ly:Number):Boolean
		{
			return contentHitTest(lx, ly);
		}

		public function hitTestFromParent(px:Number, py:Number):Boolean
		{
			var lx:Number, ly:Number;
			if (_skew) {
				var det:Number = _ma * _md - _mb * _mc;
				if (det == 0)
					return false;
				var sdx:Number = px - x;
				var sdy:Number = py - y;
				lx = (_md * sdx - _mc * sdy) / det;
				ly = (-_mb * sdx + _ma * sdy) / det;
			} else {
				if (scaleX == 0 || scaleY == 0)
					return false;
				if (_rotation == 0) {
					lx = (px - x) / scaleX;
					ly = (py - y) / scaleY;
				} else {
					var dx:Number = px - x;
					var dy:Number = py - y;
					lx = (dx * _rotCos + dy * _rotSin) / scaleX;
					ly = (-dx * _rotSin + dy * _rotCos) / scaleY;
				}
			}
			return hitTestLocal(lx, ly);
		}

		// Does (px, py) in this object's parent space fall inside this object's bounds?
		// Zero allocation; matches boundsThrough(localMatrix()).
		internal function hitTestBoundsFromParent(px:Number, py:Number):Boolean
		{
			return boundsMeasure(2, 0, 0, 0, 0, 0, 0) &&
				px >= measL && px < measR && py >= measT && py < measB;
		}

		// shapeFlag is taken as false: the bounding box decides
		public function hitTestPoint(x:Number, y:Number, shapeFlag:Boolean = false):Boolean
		{
			if (shapeFlag) {
				if (!stageToLocalXY(x, y))
					return false;
				return hitTestLocal(hitLocalX, hitLocalY);
			}
			concatenatedNow();
			return boundsMeasure(0, cA, cB, cC, cD, cX, cY) &&
				x >= measL && x < measR && y >= measT && y < measB;
		}

		// What the mouse goes to (DisplayObjectContainer.mouseTargetAt): the same as
		// hitTestPoint, except where the mouse's area is not what is drawn -- a SimpleButton's
		// is its hitTestState (Flash: mouse picking and hitTestPoint differ there).
		public function mouseHitTest(x:Number, y:Number):Boolean
		{
			return hitTestPoint(x, y);
		}

		// ---- drawing (the Stage onto the screen, BitmapData.draw(displayObject)) --------------------
		// m: this object's space -> the target's pixels [a, b, c, d, tx, ty]; ct: the colour
		// transform so far [redMul, greenMul, blueMul, alphaMul, redOff, greenOff, blueOff, alphaOff].

		// the object's own content (Bitmap: its picture, TextField: its text); children are drawn by
		// DisplayObjectContainer.renderTree
		public function renderContent(target:BitmapData, m:Matrix, ct:ColorTransform):void
		{
		}

		public function renderTree(target:BitmapData, m:Matrix, ct:ColorTransform):void
		{
			drawContent(target, m, ct);
		}

		// renderTree clipped by scrollRect (the rectangle (0, 0, width, height) of the object's space shows
		// its content from (x, y) on) and by mask (the mask object drawn where it is on the stage: the
		// object shows where the mask has pixels). Drawn into layers, then copied onto the target as one
		// picture. ADAPTATION: the clip of a rotated object is the bounding box of its rectangle; the mask's
		// alpha is used as it is (Flash: a vector mask is all or nothing unless both are cacheAsBitmap).
		public function renderClipped(target:BitmapData, m:Matrix, ct:ColorTransform):void
		{
			var ma:Array = [m.a, m.b, m.c, m.d, m.tx, m.ty];
			var cm:Array = ma;
			var b:Array;
			if (scrollRect != null) {
				cm = concatMatrix([1, 0, 0, 1, -scrollRect.x, -scrollRect.y], ma);
				b = rectThrough(0, 0, scrollRect.width, scrollRect.height, ma);
			} else {
				b = boundsThrough(ma);
			}
			var maskM:Array = null;
			if (_mask != null) {
				// the stage -> target transform, then the mask where it is on the stage
				var stageToTarget:Array = concatMatrix(invertMatrix(concatenatedMatrix()), ma);
				maskM = concatMatrix(_mask.concatenatedMatrix(), stageToTarget);
				var mb:Array = _mask.boundsThrough(maskM);
				b = (b == null || mb == null) ? null : [Math.max(b[0], mb[0]), Math.max(b[1], mb[1]), Math.min(b[2], mb[2]), Math.min(b[3], mb[3])];
			}
			if (b == null)
				return;
			var x0:int = Math.max(0, Math.floor(b[0])), y0:int = Math.max(0, Math.floor(b[1]));
			var x1:int = Math.min(target.width, Math.ceil(b[2])), y1:int = Math.min(target.height, Math.ceil(b[3]));
			if (x1 <= x0 || y1 <= y0)
				return;
			var w:int = x1 - x0, h:int = y1 - y0;
			var area:Rectangle = new Rectangle(0, 0, w, h);
			var origin:Point = new Point(0, 0);
			// the same as at the last draw: the picture made then, kept in a bitmap of its own. A mask is drawn in software
			// (two layers and their product, then an upload), also for things that stand still: 25 ms a frame in GROW CUBE's
			// late game in Azahar, 2026-12-17
			var key:Number = clipKey(cm, maskM, ct, x0, y0, w, h);
			if (_clipBd != null && _clipMade == key) { // (NaN, not known: never the same)
				showClip(target, _clipBd, x0, y0, w, h);
				return;
			}
			clipsDrawn++;
			// what changes is put together on the GPU; what has stood still for a while is made once more, on the CPU, and kept
			// as a picture like any other. (ADAPTATION: the GPU rounds in its own way, seen in single steps of 255, a few more at a moving edge)
			_clipStill = key == _clipSeen ? _clipStill + 1 : 0;
			_clipSeen = key;
			if (_mask != null && w * h >= CLIP_GPU_MIN && _clipStill < CLIP_STILL) {
				// (one more pixel at the right and below, which nothing shows in: showClip reads half of it)
				var below:BitmapData = GraphicsRaster.maskLayer(target, w + 1, h + 1);
				var above:BitmapData = below != null ? GraphicsRaster.maskLayer(target, w + 1, h + 1) : null;
				if (above != null) {
					renderTree(below, new Matrix(cm[0], cm[1], cm[2], cm[3], cm[4] - x0, cm[5] - y0), ct);
					_mask.renderTree(above, new Matrix(maskM[0], maskM[1], maskM[2], maskM[3], maskM[4] - x0, maskM[5] - y0), null);
					below.draw(above, null, null, "alpha", new Rectangle(0, 0, w + 1, h + 1));
					showClip(target, below, x0, y0, w, h);
					return;
				}
			}
			var content:BitmapData = _mask != null ? cutLayer(w, h) : layerOf(w, h);
			content.fillRect(area, 0);
			renderTree(content, new Matrix(cm[0], cm[1], cm[2], cm[3], cm[4] - x0, cm[5] - y0), ct);
			var shown:BitmapData = content;
			if (_mask != null) {
				var maskLayer:BitmapData = cutLayer(w, h);
				maskLayer.fillRect(area, 0);
				_mask.renderTree(maskLayer, new Matrix(maskM[0], maskM[1], maskM[2], maskM[3], maskM[4] - x0, maskM[5] - y0), null);
				// kept (not twice in a frame: a recorded command still reads the pixels). A bitmap a little larger does: what
				// moves under a mask changes its size by a few pixels from one picture to the next
				if (key == key && w * h <= CACHE_MAX_PIXELS && _clipFrame != layerFrame) {
					if (_clipBd == null || _clipBd.width < w || _clipBd.height < h || _clipBd.width * _clipBd.height > 2 * w * h + 4096)
						_clipBd = new BitmapData(w, h, true, 0);
					shown = _clipBd;
					_clipMade = key;
					_clipFrame = layerFrame;
				} else {
					shown = layerOf(w, h);
				}
				shown.fillRect(new Rectangle(0, 0, w + 1, h + 1), 0);
				shown.copyPixels(content, area, origin, maskLayer, origin, false);
				_cuts -= 2;
				showClip(target, shown, x0, y0, w, h);
				return;
			}
			target.copyPixels(shown, area, new Point(x0, y0), null, null, true);
		}

		// a masked picture onto the target: smoothed, which shows where the target is a stage smaller on the screen than in the
		// file (a picture on the CPU was drawn with gaps there, one on the GPU was not)
		private static function showClip(target:BitmapData, picture:BitmapData, x0:int, y0:int, w:int, h:int):void
		{
			target.draw(picture, new Matrix(1, 0, 0, 1, x0, y0), null, null, new Rectangle(x0, y0, w, h), true);
		}

		public static var clipsDrawn:int = 0; // how many masked or cut pictures were put together (a test counts them)
		private var _clipBd:BitmapData;
		private var _clipMade:Number = NaN;
		private var _clipSeen:Number = NaN;
		private var _clipStill:int = 0;
		private static const CLIP_STILL:int = 8; // draws that look the same before the picture is made
		private static const CLIP_GPU_MIN:int = 1024; // pixels: fewer are quicker on the CPU than two changes of the render target
		private var _clipFrame:int = -1;

		// DisplayObject.filters: rendered into an offscreen bitmap, passed through each BitmapFilter.applyTo,
		// and cached in _filterBd while the object's content, 2x2 matrix and filter parameters stay the same
		// (translation and alpha/colorTransform reuse the cached picture as a single GPU draw).
		private static const FILTER_MAX_PIXELS:int = 163840;
		private static var _ignoreSelfFilter:DisplayObject = null;
		private var _filterBd:BitmapData;
		private var _filterKey:Number = NaN;
		private var _filterW:int = 0;
		private var _filterH:int = 0;
		private var _filterOffX:Number = 0;
		private var _filterOffY:Number = 0;
		private var _filterFrame:int = -1;

		public function renderFiltered(target:BitmapData, m:Matrix, ct:ColorTransform):void
		{
			var fl:Array = filters;
			var n:int = fl != null ? fl.length : 0;
			if (n == 0) {
				renderTree(target, m, ct);
				return;
			}
			var px:int = 0, py:int = 0;
			var fKey:Number = n * 13.7;
			var i:int;
			var f:BitmapFilter;
			for (i = 0; i < n; i++) {
				f = fl[i] as BitmapFilter;
				if (f != null) {
					px += f.padX();
					py += f.padY();
					fKey = f.filterKey(fKey);
				}
			}
			if (px > 64)
				px = 64;
			if (py > 64)
				py = 64;
			if (!boundsMeasure(0, m.a, m.b, m.c, m.d, m.tx, m.ty))
				return;
			var ux0:int = Math.floor(measL) - px;
			var uy0:int = Math.floor(measT) - py;
			var ux1:int = Math.ceil(measR) + px;
			var uy1:int = Math.ceil(measB) + py;
			if (ux1 <= 0 || uy1 <= 0 || ux0 >= target.width || uy0 >= target.height)
				return;
			var w:int = ux1 - ux0, h:int = uy1 - uy0;
			var clipped:Boolean = false;
			if (w * h > FILTER_MAX_PIXELS) {
				if (ux0 < 0) ux0 = 0;
				if (uy0 < 0) uy0 = 0;
				if (ux1 > target.width) ux1 = target.width;
				if (uy1 > target.height) uy1 = target.height;
				w = ux1 - ux0;
				h = uy1 - uy0;
				clipped = true;
				if (w <= 0 || h <= 0 || w * h > FILTER_MAX_PIXELS) {
					renderTree(target, m, ct);
					return;
				}
			}
			// Compute a translation-invariant key (content + 2x2 matrix + filters) so moving or fading
			// filtered objects reuse _filterBd without re-running the filters.
			var key:Number = NaN;
			if (!clipped) {
				var wasBad:Boolean = sigBad;
				var wasIgn:DisplayObject = _ignoreSelfFilter;
				sigBad = false;
				_ignoreSelfFilter = this;
				var contentKey:Number = sigOf(w * 3.7 + h * 5.3);
				var bad:Boolean = sigBad;
				sigBad = wasBad;
				_ignoreSelfFilter = wasIgn;
				if (!bad) {
					// Subtract this object's own x/y/alpha from contentKey? sigBase already included x/y/alpha,
					// so use a translation-invariant key when x/y changed by checking only 2x2 + children + filters:
					key = (((fKey * 0.97 + m.a * 7.1 + m.b * 11.3 + m.c * 13.7 + m.d * 17.9) * 0.97 + contentKey) * 0.97 + px * 2.3 + py * 2.9);
				}
			}
			if (_filterBd != null && _filterKey == key && _filterW == w && _filterH == h) {
				drawFilteredPic(target, _filterBd, m.tx - _filterOffX, m.ty - _filterOffY, w, h, ct);
				return;
			}
			var offX:Number = m.tx - ux0;
			var offY:Number = m.ty - uy0;
			var area:Rectangle = new Rectangle(0, 0, w, h);
			var origin:Point = new Point(0, 0);
			var buf:BitmapData;
			var keep:Boolean = (key == key && w * h <= CACHE_MAX_PIXELS && _filterFrame != layerFrame);
			if (keep) {
				if (_filterBd == null || _filterBd.width < w || _filterBd.height < h || _filterBd.width * _filterBd.height > 2 * w * h + 4096)
					_filterBd = new BitmapData(w, h, true, 0);
				buf = _filterBd;
			} else {
				buf = layerOf(w, h);
			}
			buf.fillRect(area, 0);
			// Render the object's tree with its own transform (excluding outer ct, which is applied when
			// drawing the filtered bitmap onto target). Temporarily pass ct=null so alpha/tint don't bust cache.
			var savedAlpha:Number = alpha;
			var savedCt:Array = _ct;
			alpha = 1;
			_ct = null;
			renderTree(buf, new Matrix(m.a, m.b, m.c, m.d, offX, offY), null);
			alpha = savedAlpha;
			_ct = savedCt;
			for (i = 0; i < n; i++) {
				f = fl[i] as BitmapFilter;
				if (f != null)
					f.applyTo(buf, buf, area, origin);
			}
			if (keep) {
				_filterKey = key;
				_filterW = w;
				_filterH = h;
				_filterOffX = offX;
				_filterOffY = offY;
				_filterFrame = layerFrame;
			}
			drawFilteredPic(target, buf, ux0, uy0, w, h, ct);
		}

		private static function drawFilteredPic(target:BitmapData, pic:BitmapData, x0:Number, y0:Number, w:int, h:int, ct:ColorTransform):void
		{
			var noCt:Boolean = ct == null || (ct.redMultiplier == 1 && ct.greenMultiplier == 1 && ct.blueMultiplier == 1 &&
				ct.alphaMultiplier == 1 && ct.redOffset == 0 && ct.greenOffset == 0 && ct.blueOffset == 0 && ct.alphaOffset == 0);
			if (noCt && x0 == Math.floor(x0) && y0 == Math.floor(y0)) {
				target.copyPixels(pic, new Rectangle(0, 0, w, h), new Point(x0, y0), null, null, true);
			} else {
				target.draw(pic, new Matrix(1, 0, 0, 1, x0, y0), ct, null, new Rectangle(Math.floor(x0), Math.floor(y0), w + 1, h + 1), false);
			}
		}

		// a number made of all that renderClipped's picture depends on (sigOf); NaN: not known
		private function clipKey(cm:Array, maskM:Array, ct:ColorTransform, x0:int, y0:int, w:int, h:int):Number
		{
			if (scrollRect != null || blendFromAbove != null)
				return NaN;
			var was:Boolean = sigBad;
			sigBad = false;
			var key:Number = sigOf(w * 3.7 + h * 5.3);
			var bad:Boolean = sigBad;
			sigBad = was;
			if (bad)
				return NaN;
			key = mixMatrix(key, cm, x0, y0);
			if (maskM != null)
				key = mixMatrix(key, maskM, x0, y0);
			if (ct != null)
				key = ((((((((key * 0.97 + ct.redMultiplier * 3.1) * 0.97 + ct.greenMultiplier * 4.1) * 0.97 + ct.blueMultiplier * 5.1) * 0.97 +
					ct.alphaMultiplier * 6.1) * 0.97 + ct.redOffset * 7.1) * 0.97 + ct.greenOffset * 8.1) * 0.97 + ct.blueOffset * 9.1) * 0.97 +
					ct.alphaOffset * 10.1);
			return key;
		}

		private static function mixMatrix(h:Number, m:Array, x0:int, y0:int):Number
		{
			return (h * 0.97 + m[0] * 7.1 + m[1] * 11.3 + m[2] * 13.7 + m[3] * 17.9) * 0.97 + (m[4] - x0) * 1.31 + (m[5] - y0) * 1.73;
		}

		// the bounds [x0, y0, x1, y1] of the rectangle (x, y, w, h) through m
		public static function rectThrough(x:Number, y:Number, w:Number, h:Number, m:Array):Array
		{
			var xs:Array = [x, x + w, x, x + w], ys:Array = [y, y, y + h, y + h];
			var b:Array = null;
			for (var i:int = 0; i < 4; i++) {
				var px:Number = m[0] * xs[i] + m[2] * ys[i] + m[4], py:Number = m[1] * xs[i] + m[3] * ys[i] + m[5];
				b = b == null ? [px, py, px, py] : [Math.min(b[0], px), Math.min(b[1], py), Math.max(b[2], px), Math.max(b[3], py)];
			}
			return b;
		}

		// ---- the GPU path (platform/flash/flash_port.c) ----------------------------------------------
		// The stage is drawn into layerTarget while the draws are recorded as GPU commands (flash/gpu.h).
		// A Bitmap is one recorded draw. What is drawn pixel by pixel (text, vector shapes: pixelContent)
		// would not be recorded: it is drawn into a small bitmap of its own first ("layer"), and that
		// bitmap goes into the target as one recorded copy.
		public static var layerTarget:BitmapData = null;
		private static var layerPool:Array = [];
		private static var layerUsed:int = 0;

		// every frame, before the stage is drawn: the layers of the last frame may be used again
		public static function layersBegin():void
		{
			layerUsed = 0;
			_cuts = 0;
			layerFrame++;
			bakeBudget = BAKES_PER_FRAME;
		}
		// pictures SwfClip may still make this frame: a clip of hundreds of children that changes as a whole (a restart)
		// would make all its pictures in one frame, half a second
		public static const BAKES_PER_FRAME:int = 3;
		// ADAPTATION: the 3D picture is on and the game's port gives its draws depths (platform/flash/port_hooks.h
		// PortHooks_layered): a picture of many children (SwfClip) would have one depth for all of them, so none is made
		public static var bakeOff:Boolean = false;
		public static var bakeBudget:int = BAKES_PER_FRAME;
		// ADAPTATION: the top screen shows the stage smaller than it is (platform/flash/flash_port.c, a 494 px stage on the 400 px
		// screen): text and vector shapes drawn pixel by pixel at the stage's size were shown with every fifth column and row
		// left out, and their letters broke (Microputt's message box, 2026-12-19). Their layers are drawn smoothed then, as
		// the PC's picture of the screen is
		public static var layerSmooth:Boolean = false;
		private static var layerFrame:int = 0;

		// the key of what renderContent draws, when only it decides (-1: no cache; Sprite, Shape: their
		// Graphics)
		public function contentCacheKey():int
		{
			return -1;
		}

		// The rasterized content of a small vector object is kept while its Graphics, its matrix and its
		// bitmap fills stay the same, and its colour multipliers are applied when it is drawn onto the
		// target (a GPU tint; Flash also applies an object's alpha to the object as a whole). Before, every
		// vector object was rasterized again every frame and its layer uploaded again: Level Up!'s splash
		// wipe (36 bitmap-filled squares fading) cost ~45 ms a frame on the 3DS in raster, clears and
		// cache flushes (tools/azahar/azahar_profile.py, 2026-11-21).
		private static const CACHE_MAX_PIXELS:int = 65536;
		private var _cacheBd:BitmapData;
		private var _cacheKey:int;
		private var _cacheMa:Number = 0;
		private var _cacheMb:Number = 0;
		private var _cacheMc:Number = 0;
		private var _cacheMd:Number = 0;
		private var _cacheMtx:Number = 0;
		private var _cacheMty:Number = 0;
		private var _cacheHasM:Boolean = false;
		private var _cacheFrame:int = -1;

		// does renderContent draw pixel by pixel (text, vector shapes)?
		public function pixelContent():Boolean
		{
			return false;
		}

		// does the GPU draw renderContent by itself into target (Shape, Sprite: their Graphics.recordableOn)?
		public function contentRecordable(target:BitmapData, m:Matrix, ct:ColorTransform):Boolean
		{
			return false;
		}

		// renderContent, through a layer when the target is the recorded stage picture
		public function drawContent(target:BitmapData, m:Matrix, ct:ColorTransform):void
		{
			// a layer for the stage picture, and for a bitmap whose drawing is recorded for the GPU (a
			// camera buffer that became a GPU surface: Flixel's FlxPath.drawDebug draws FlxG.flashGfxSprite
			// into Camera.buffer; written straight into its pixels, the path never showed)
			if (!pixelContent() || (target != layerTarget && !NativePicture.recorded(target))) {
				renderContent(target, m, ct);
				return;
			}
			// filled rectangles of one colour or of a gradient along one axis: GPU commands straight into the
			// target, no layer rasterized and uploaded (Kingdom's Sky and Haze, a new Shape every time: a new
			// 288x160 cache layer twice a frame while the weather changed, 2026-11-27)
			if (contentRecordable(target, m, ct)) {
				renderContent(target, m, ct);
				return;
			}
			if (!boundsMeasure(1, m.a, m.b, m.c, m.d, m.tx, m.ty))
				return;
			// a stroke reaches past the path: a margin
			var x0:int = Math.max(0, Math.floor(measL) - 2), y0:int = Math.max(0, Math.floor(measT) - 2);
			var x1:int = Math.min(target.width, Math.ceil(measR) + 2), y1:int = Math.min(target.height, Math.ceil(measB) + 2);
			if (x1 <= x0 || y1 <= y0)
				return;
			var w:int = x1 - x0, h:int = y1 - y0;
			var tx:Number = m.tx - x0, ty:Number = m.ty - y0;
			var key:int = contentCacheKey();
			var noOff:Boolean = ct == null || (ct.redOffset == 0 && ct.greenOffset == 0 && ct.blueOffset == 0 && ct.alphaOffset == 0);
			if (key != -1 && w * h <= CACHE_MAX_PIXELS && noOff) {
				var same:Boolean = _cacheBd != null && _cacheKey == key && _cacheBd.width == w && _cacheBd.height == h &&
					_cacheHasM && _cacheMa == m.a && _cacheMb == m.b && _cacheMc == m.c &&
					_cacheMd == m.d && _cacheMtx == tx && _cacheMty == ty;
				// drawn again with other content in the same frame: a recorded command still reads the
				// cache's pixels, so this one takes a layer
				if (same || _cacheFrame != layerFrame) {
					if (!same) {
						if (_cacheBd == null || _cacheBd.width != w || _cacheBd.height != h) {
							_cacheBd = new BitmapData(w, h, true, 0);
						} else {
							_scratchRect.x = 0; _scratchRect.y = 0; _scratchRect.width = w; _scratchRect.height = h;
							_cacheBd.fillRect(_scratchRect, 0);
						}
						_scratchLmMx.a = m.a; _scratchLmMx.b = m.b; _scratchLmMx.c = m.c;
						_scratchLmMx.d = m.d; _scratchLmMx.tx = tx; _scratchLmMx.ty = ty;
						renderContent(_cacheBd, _scratchLmMx, null);
						_cacheKey = key;
						_cacheMa = m.a; _cacheMb = m.b; _cacheMc = m.c;
						_cacheMd = m.d; _cacheMtx = tx; _cacheMty = ty;
						_cacheHasM = true;
						_cacheFrame = layerFrame;
					}
					var plain:Boolean = ct == null || (ct.redMultiplier == 1 && ct.greenMultiplier == 1 && ct.blueMultiplier == 1 && ct.alphaMultiplier == 1);
					if (plain && !(layerSmooth && target == layerTarget)) {
						_scratchRect.x = 0; _scratchRect.y = 0; _scratchRect.width = w; _scratchRect.height = h;
						_scratchPt.x = x0; _scratchPt.y = y0;
						target.copyPixels(_cacheBd, _scratchRect, _scratchPt, null, null, true);
					} else {
						_scratchMx.a = 1; _scratchMx.b = 0; _scratchMx.c = 0; _scratchMx.d = 1; _scratchMx.tx = x0; _scratchMx.ty = y0;
						target.draw(_cacheBd, _scratchMx, plain ? null : ct, null, null, layerSmooth && target == layerTarget);
					}
					return;
				}
			}
			_scratchLmMx.a = m.a; _scratchLmMx.b = m.b; _scratchLmMx.c = m.c;
			_scratchLmMx.d = m.d; _scratchLmMx.tx = tx; _scratchLmMx.ty = ty;
			var layer:BitmapData = layerOf(w, h);
			_scratchRect.x = 0; _scratchRect.y = 0; _scratchRect.width = w; _scratchRect.height = h;
			layer.fillRect(_scratchRect, 0);
			renderContent(layer, _scratchLmMx, ct);
			_scratchRect.x = 0; _scratchRect.y = 0; _scratchRect.width = w; _scratchRect.height = h;
			_scratchPt.x = x0; _scratchPt.y = y0;
			if (layerSmooth && target == layerTarget) {
				_scratchMx.a = 1; _scratchMx.b = 0; _scratchMx.c = 0; _scratchMx.d = 1; _scratchMx.tx = x0; _scratchMx.ty = y0;
				_scratchRect.x = x0; _scratchRect.y = y0; // (the layer may be larger: only its w x h part)
				target.draw(layer, _scratchMx, null, null, _scratchRect, true);
			} else {
				target.copyPixels(layer, _scratchRect, _scratchPt, null, null, true);
			}
		}

		// a transparent bitmap of at least w x h that is not used yet this frame (a recorded command
		// reads its pixels until the frame is drawn)
		private static function layerOf(w:int, h:int):BitmapData
		{
			var bd:BitmapData = layerUsed < layerPool.length ? layerPool[layerUsed] : null;
			if (bd == null || bd.width < w || bd.height < h) {
				var nw:int = bd == null ? w : Math.max(w, bd.width), nh:int = bd == null ? h : Math.max(h, bd.height);
				if (bd != null)
					bd.dispose();
				bd = new BitmapData(nw, nh, true, 0);
				layerPool[layerUsed] = bd;
			}
			layerUsed++;
			return bd;
		}

		// what is under a mask and the mask: just as large as the part that shows, for nothing else of them is drawn then
		// (layerOf's are as large as the largest one so far: 155 x 216 pixels were filled for 50 x 35 of them, GROW CUBE).
		// Only copied from, never drawn onto the screen: free again after the copy, a mask inside a mask takes the next two
		private static var _cutPool:Array = [];
		private static var _cuts:int = 0;
		private static function cutLayer(w:int, h:int):BitmapData
		{
			var bd:BitmapData = _cuts < _cutPool.length ? _cutPool[_cuts] : null;
			if (bd == null || bd.width != w || bd.height != h) {
				if (bd != null)
					bd.dispose();
				bd = new BitmapData(w, h, true, 0);
				_cutPool[_cuts] = bd;
			}
			_cuts++;
			return bd;
		}

		// a child's colour transform: its alpha on top of the parent's
		public static function withAlpha(ct:Array, alpha:Number):Array
		{
			return [ct[0], ct[1], ct[2], ct[3] * alpha, ct[4], ct[5], ct[6], ct[7]];
		}

		// transform.colorTransform (its alpha multiplier is the object's alpha in Flash: kept apart here)
		private var _ct:Array;

		public function ownColorTransform():Array
		{
			var c:Array = _ct != null ? _ct : IDENTITY_CT;
			return [c[0], c[1], c[2], alpha, c[4], c[5], c[6], c[7]];
		}

		public function setOwnColorTransform(c:Array):void
		{
			alpha = c[3];
			_ct = [c[0], c[1], c[2], 1, c[4], c[5], c[6], c[7]];
		}

		// first `inner` (the object's), then `outer` (what is around it)
		public static function composeCT(inner:Array, outer:Array):Array
		{
			return [inner[0] * outer[0], inner[1] * outer[1], inner[2] * outer[2], inner[3] * outer[3],
				inner[4] * outer[0] + outer[4], inner[5] * outer[1] + outer[5], inner[6] * outer[2] + outer[6], inner[7] * outer[3] + outer[7]];
		}

		// the colour transform a child is drawn with: its own on top of ct
		public function childCT(ct:Array):Array
		{
			if (_ct == null)
				return alpha == 1 ? ct : withAlpha(ct, alpha);
			return composeCT(ownColorTransform(), ct);
		}

		public function childCTTo(ct:ColorTransform, dst:ColorTransform):ColorTransform
		{
			if (_ct == null) {
				if (alpha == 1)
					return ct;
				if (ct == null) {
					dst.redMultiplier = 1; dst.greenMultiplier = 1; dst.blueMultiplier = 1; dst.alphaMultiplier = alpha;
					dst.redOffset = 0; dst.greenOffset = 0; dst.blueOffset = 0; dst.alphaOffset = 0;
					return dst;
				}
				dst.redMultiplier = ct.redMultiplier; dst.greenMultiplier = ct.greenMultiplier;
				dst.blueMultiplier = ct.blueMultiplier; dst.alphaMultiplier = ct.alphaMultiplier * alpha;
				dst.redOffset = ct.redOffset; dst.greenOffset = ct.greenOffset;
				dst.blueOffset = ct.blueOffset; dst.alphaOffset = ct.alphaOffset;
				return dst;
			}
			var inner:Array = _ct;
			if (ct == null) {
				dst.redMultiplier = inner[0]; dst.greenMultiplier = inner[1];
				dst.blueMultiplier = inner[2]; dst.alphaMultiplier = alpha;
				dst.redOffset = inner[4]; dst.greenOffset = inner[5];
				dst.blueOffset = inner[6]; dst.alphaOffset = inner[7];
				return dst;
			}
			dst.redMultiplier = inner[0] * ct.redMultiplier;
			dst.greenMultiplier = inner[1] * ct.greenMultiplier;
			dst.blueMultiplier = inner[2] * ct.blueMultiplier;
			dst.alphaMultiplier = alpha * ct.alphaMultiplier;
			dst.redOffset = inner[4] * ct.redMultiplier + ct.redOffset;
			dst.greenOffset = inner[5] * ct.greenMultiplier + ct.greenOffset;
			dst.blueOffset = inner[6] * ct.blueMultiplier + ct.blueOffset;
			dst.alphaOffset = inner[7] * ct.alphaMultiplier + ct.alphaOffset;
			return dst;
		}

		public function get transform():Transform
		{
			return new Transform(this);
		}

		public function set transform(t:Transform):void
		{
			var m:flash.geom.Matrix = t.matrix;
			var c:flash.geom.ColorTransform = t.colorTransform;
			var tr:Transform = new Transform(this);
			tr.matrix = m;
			tr.colorTransform = c;
		}

		public static const IDENTITY_CT:Array = [1, 1, 1, 1, 0, 0, 0, 0];

		// BitmapData.draw(this, matrix, colorTransform): the object's content and children through
		// matrix; its own x, y, scale, rotation, alpha and visible are not used (Flash)
		public function drawOnto(target:BitmapData, hasMatrix:Boolean, matrix:Matrix, hasColorTransform:Boolean, colorTransform:ColorTransform,
			blendMode:String = null, clipRect:Rectangle = null, smoothing:Boolean = false):void
		{
			var m:Matrix = (hasMatrix && matrix != null) ? matrix : IDENTITY_MX;
			var ct:ColorTransform = (hasColorTransform && colorTransform != null) ? colorTransform : null;
			if ((blendMode == null || blendMode == "normal") && clipRect == null) {
				renderTree(target, m, ct);
				return;
			}
			// a blend mode or a clip (they were dropped: audit GFX-03, 2026-11-25): the object drawn into a
			// clear layer of the target's size, the layer drawn onto the target with them
			var layer:BitmapData = new BitmapData(target.width, target.height, true, 0);
			renderTree(layer, m, ct);
			target.draw(layer, null, null, blendMode, clipRect, smoothing);
			layer.dispose();
		}

		public function hitTestObject(obj:DisplayObject):Boolean
		{
			if (obj == null)
				return false;
			concatenatedNow();
			if (!boundsMeasure(0, cA, cB, cC, cD, cX, cY))
				return false;
			var al:Number = measL, at:Number = measT, ar:Number = measR, ab:Number = measB;
			obj.concatenatedNow();
			if (!obj.boundsMeasure(0, cA, cB, cC, cD, cX, cY))
				return false;
			return al < measR && measL < ar && at < measB && measT < ab;
		}
	}
}
