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
	import flash.events.UncaughtErrorEvents;
	import flash.filters.BitmapFilter;
	import flash.filters.BlurFilter;
	import flash.filters.GlowFilter;
	import flash.filters.DropShadowFilter;
	import flash.filters.ColorMatrixFilter;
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
		private var _alpha:Number = 1;
		public function get alpha():Number { return _alpha; }
		// Flash keeps it in 1/256ths, cut towards 0 (Flash Player 32: 0.732 reads 0.73046875), so a fade by small
		// steps goes at Flash's pace; NaN is 0
		public function set alpha(value:Number):void { _alpha = int(value * 256) / 256; }
		public var visible:Boolean = true;
		private var _cacheAsBitmap:Boolean = false;
		// (an object with filters is always cached: it reads true, and what was set comes back when they go)
		public function get cacheAsBitmap():Boolean { return _cacheAsBitmap || ownFilters.length > 0; }
		public function set cacheAsBitmap(value:Boolean):void { _cacheAsBitmap = value; }
		// ADAPTATION: the 3D picture. A game's port/ may say how deep a child of a container lies (-1 out of the screen .. 0 on it ..
		// 1 far behind it: flash.h Stereo_enter); all that is in it goes there. NaN: where its container is
		public var stereoDepth:Number = NaN;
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
			if (value == null)
				return;
			// a mask masks one object: the one it masked before has none now (OpenFL's test_mask, which Adobe AIR runs as well);
			// a mask layer of a timeline cuts all the objects up to its clip depth
			var before:DisplayObject = value._maskOwner;
			if (before != null && before != this && !value._maskLayer && before._mask == value)
				before._mask = null;
			value._maskOwner = this;
		}
		private var _maskLayer:Boolean = false;
		internal var _wasShown:Boolean = false; // it heard a broadcast event on the stage or in a container: from then on no list of listeners holds it off the stage
		// a mask layer of a SWF's timeline (SwfClip, clipDepth): Flash never draws it, also in a frame where nothing
		// lies in its range (it masks nothing then, and was drawn like any shape: GROW CUBE's black slab)
		public function setMaskLayer():void { _maskLayer = true; }
		public function isMaskObject():Boolean
		{
			return _maskLayer || (_maskOwner != null && _maskOwner._mask == this);
		}
		// hitTestPoint with shapeFlag: what the mask cuts away is not hit (Ruffle: MovieClip hit_test_shape). Here the point is
		// in the space of this object's parent, where the mask of a SWF's timeline lies as well; elsewhere it is asked on the stage
		internal function maskHitFromParent(px:Number, py:Number):Boolean
		{
			if (_mask == null)
				return true;
			if (_mask._parent == _parent)
				return _mask.hitTestFromParent(px, py);
			var at:Point = _parent.localToGlobal(new Point(px, py));
			return _mask.hitShape(at.x, at.y);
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
			if (scrollRect != null || (blendMode != "normal" && blendMode != "layer" && !selfFilter) ||
					(_mask != null && _mask._parent != _parent)) {
				sigBad = true;
				return h;
			}
			if (_mask != null) {
				// a mask layer of the same parent (a timeline's clipDepth): what the mask looks like decides what shows
				var wasMask:Boolean = asMask;
				asMask = !(cacheAsBitmap && _mask.cacheAsBitmap);
				h = _mask.sigOf(asMask ? h : h + 0.71);
				asMask = wasMask;
				if (sigBad)
					return h;
			}
			if (!selfFilter && ownFilters.length > 0) {
				// a filtered child is its own picture too: the filters' complete keys say what it paints
				h = h * 0.97 + ownFilters.length * 1.3;
				for (var fi:int = 0; fi < ownFilters.length; fi++) {
					var bf:BitmapFilter = ownFilters[fi] as BitmapFilter;
					if (bf == null) {
						sigBad = true;
						return h;
					}
					var fk:Number = bf.sigKey(h);
					if (fk != fk) {
						sigBad = true;
						return h;
					}
					h = fk;
				}
			}
			if (selfFilter) {
				if (!_flatSelf)
					h = h * 0.97 + scaleX * 37.1 + scaleY * 41.3 + _rotation * 0.57;
			} else {
				h = h * 0.97 + x * 1.31 + y * 1.73 + scaleX * 37.1 + scaleY * 41.3 + _rotation * 0.57 + alpha * 53.9;
			}
			if (_skew && !(selfFilter && _flatSelf))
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
			dropLayers();
			alpha = 1;
			_ct = null;
			visible = true;
			blendMode = "normal";
			scrollRect = null;
			cacheAsBitmap = false;
			mask = null;
			if (ownFilters.length > 0)
				ownFilters = [];
			_filterLocSeen = NaN;
		}

		// the pictures the object keeps of itself (under its mask, filtered): made again when
		// it is drawn
		private function dropLayers():void
		{
			_clipBd = null;
			_clipMade = NaN;
			_filterBd = null;
			_filterKey = NaN;
			_filterSrcBd = null;
			_filterSrcKey = NaN;
			_filterLocBd = null;
			_filterLocKey = NaN;
		}

		// all of them (MovieClip: also those of runs of its children)
		protected function dropPictures():void
		{
			dropLayers();
			_cacheBd = null;
			_cacheHasM = false;
		}

		private static var _keepers:Dictionary = new Dictionary(true); // the objects that have made such a picture
		private static var _keepersChange:Boolean = false; // written now: urgent, called by an allocation there, leaves them
		private var _keeps:Boolean = false; // this one is among them
		private var _keptFrame:int = -1; // layerFrame when its pictures were last drawn or made

		// before the object draws or makes a picture it keeps: a recorded command reads its pixels until the frame is drawn
		internal function keepsLayers():void
		{
			_keptFrame = layerFrame;
			if (_keeps)
				return;
			_keeps = true;
			_keepersChange = true;
			_keepers[this] = true;
			_keepersChange = false;
		}

		// ADAPTATION: a block found no room in the console's memory (platform/flash/flash_port.c): the pictures kept by
		// objects this frame has not drawn go. Lume held 7 MB of them, of rooms left long ago (2026-12-22). True when
		// there were some
		public static function urgent():Boolean
		{
			var some:Boolean = layerPool.length > layerUsed || _cutPool.length > _cuts;
			if (layerPool.length > layerUsed)
				layerPool.length = layerUsed;
			if (_cutPool.length > _cuts)
				_cutPool.length = _cuts;
			if (_keepersChange)
				return some;
			for (var k:Object in _keepers) {
				var o:DisplayObject = k as DisplayObject;
				if (o != null && o._keptFrame != layerFrame) {
					o.dropPictures();
					o._keptFrame = layerFrame; // (nothing left: not counted again)
					some = true;
				}
			}
			return some;
		}

		// The document class: Flash makes it a child of the stage before its constructor runs (`stage`
		// works inside the constructor, no ADDED_TO_STAGE for it). The platform sets this just before
		// `new DocumentClass()`; the first display object made then is taken.
		public static var adoptingStage:DisplayObjectContainer;
		// the document class: only its object is taken (a display object its constructor makes before
		// super(), Snailiad's Preloader background, is not the document)
		public static var adoptingClass:Class;

		// A timeline-placed symbol: Flash attaches the object to the timeline's container before its
		// constructor body runs, so its constructor can read parent, root, stage and loaderInfo
		// (Hack Slash Crawl's loadbar: MovieClip(parent).loaderInfo in loadbar()). SwfTimeline.create sets
		// these around the linked class's constructor; only that class's own object is taken (one its
		// field initializers make before super() is not), then SwfClip puts it at its depth.
		public static var adoptingParent:DisplayObjectContainer;
		public static var adoptingParentClass:Class;

		// a loaded SWF's document: Loader sets its LoaderInfo here before the constructor, SwfTimeline.create the class
		// (root and loaderInfo work in it: Burrito Bison's Main reads root.loaderInfo.loaderURL)
		public static var adoptingInfo:LoaderInfo;
		public static var adoptingInfoClass:Class;

		internal function placeEarly(a:Number, b:Number, c:Number, d:Number):void
		{
			scaleX = Math.sqrt(a * a + b * b);
			scaleY = a * d - b * c < 0 ? -Math.sqrt(c * c + d * d) : Math.sqrt(c * c + d * d);
			turn(Math.atan2(b, a) * 180 / Math.PI);
		}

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
			if (adoptingInfo != null && (adoptingInfoClass == null || this is adoptingInfoClass)) {
				loadedBy = adoptingInfo;
				adoptingInfo = null;
				adoptingInfoClass = null;
			}
			if (adoptingParent != null && (adoptingParentClass == null || this is adoptingParentClass)) {
				var pp:DisplayObjectContainer = adoptingParent;
				adoptingParent = null;
				adoptingParentClass = null;
				pp.adoptTimeline(this);
			}
		}

		// the SWF's LoaderInfo (every display object of the program shares it)
		private static var _swfInfo:LoaderInfo;

		// UncaughtErrorEvents.tell: the program's own, null while nothing has asked for its LoaderInfo
		public static function programErrorEvents():UncaughtErrorEvents
		{
			return _swfInfo != null ? _swfInfo.uncaughtErrorEvents : null;
		}

		// the LoaderInfo of the Loader that loaded this object (Loader.finish); others share the SWF's
		// (audit OT-03, 2026-11-25: content.loaderInfo was the SWF's, not contentLoaderInfo)
		public var loadedBy:LoaderInfo;

		public function get loaderInfo():LoaderInfo
		{
			for (var o:DisplayObject = this; o != null; o = o._parent)
				if (o.loadedBy != null)
					return o.loadedBy; // (what is in a loaded SWF has the SWF's)
			if (nativeStage() == null)
				return null; // Flash: only what is on the stage has one (OpenFL's test_loaderInfo, which Adobe AIR runs as well)
			if (_swfInfo == null)
				_swfInfo = new LoaderInfo();
			return _swfInfo;
		}

		// the objects with a listener of a broadcast event, by event type: a list of BroadcastEntry in the order of their first one
		private static var _broadcast:Object = {};
		private static const CATCH_UP:int = 8; // frames an object off the stage hears at once after a wait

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

		private function updateBroadcast(type:String):void
		{
			var list:Array = _broadcast[type];
			if (list == null) {
				list = [];
				_broadcast[type] = list;
			}
			var e:BroadcastEntry = null;
			var at:int = 0;
			for (; at < list.length; at++) {
				e = list[at] as BroadcastEntry;
				if (e.isFor(this))
					break;
				e = null;
			}
			if (!hasEventListener(type)) {
				if (e != null)
					list.splice(at, 1);
				return;
			}
			if (e == null) {
				e = new BroadcastEntry();
				list.push(e);
			}
			e.hold(this, hasStrongListener(type));
		}

		// a new event of this type to every object that listens for it (a snapshot of the list). Flash Player's list keeps no object
		// alive: one that left the stage hears it until the collector frees it (T_FrameListenerOffStage, 2026-12-24). ADAPTATION: one
		// that never was on the stage or in a container is kept, for our collector runs far more often than Flash's; and while an incremental collection
		// marks, an object off the stage that it has not reached waits, as a playing clip does (MovieClip.advanceAll), and catches up
		public static function broadcast(type:String):void
		{
			var list:Array = _broadcast[type];
			if (list == null)
				return;
			var now:Array = list.slice();
			var dead:Boolean = false;
			for (var i:int = 0; i < now.length; i++) {
				var e:BroadcastEntry = now[i] as BroadcastEntry;
				var o:DisplayObject = e.object();
				if (o == null) {
					dead = true;
					continue;
				}
				if (!o.hasEventListener(type))
					continue;
				var times:int = 1;
				if (!e.onStage(o)) {
					e.behind++;
					if (!NativeWeak.reached(o))
						continue;
					times = Math.min(e.behind, CATCH_UP);
				}
				e.behind = 0;
				for (; times > 0 && o.hasEventListener(type); times--)
					o.dispatchEvent(new Event(type));
			}
			if (!dead)
				return;
			for (i = list.length - 1; i >= 0; i--)
				if ((list[i] as BroadcastEntry).object() == null)
					list.splice(i, 1);
		}

		// the pointer (mouse / touch) on the stage, set by the platform's main loop. A touch screen has
		// no pointer between touches: off the stage then (platform/flash/flash_port.c FLASH_POINTER_AWAY),
		// so a cursor the game draws at the mouse is not shown
		public static var pointerX:Number = -10000;
		public static var pointerY:Number = -10000;

		// the program has asked where the pointer is since it was set to false (Stage.nativeHearsInput)
		public static var pointerRead:Boolean = false;

		public function get mouseX():Number
		{
			pointerRead = true;
			var px:Number = pointerX <= -10000 ? 0 : pointerX;
			var py:Number = pointerY <= -10000 ? 0 : pointerY;
			return globalToLocal(new Point(px, py)).x;
		}

		public function get mouseY():Number
		{
			pointerRead = true;
			var px:Number = pointerX <= -10000 ? 0 : pointerX;
			var py:Number = pointerY <= -10000 ? 0 : pointerY;
			return globalToLocal(new Point(px, py)).y;
		}

		public var blendMode:String = "normal";
		// ADAPTATION: Flash draws a container with a blend mode as one picture and blends that. Here the pictures in
		// it (Bitmap, a timeline's shape, a Graphics drawing, a text) are each drawn with it, without a layer of the stage's
		// size every frame: the same where they do not overlap.
		public static var blendFromAbove:String;

		public function drawBlend():String
		{
			if (blendDone == this)
				return "normal";
			return blendMode != "normal" || blendFromAbove == null ? blendMode : blendFromAbove;
		}
		// the object that is drawn into a picture of its own just now: its blend mode is used when that picture is drawn
		public static var blendDone:DisplayObject;

		// "alpha" and "erase" change the alpha of what is below them, and "layer" is what they are made for: the object and its
		// children are put together in a picture of their own, so they cut only that. (T_LayerErase, @layer_group: Demons vs
		// Fairyland darkens its map with a layer and erases the range of a tower from it, 2026-12-23.) ADAPTATION: a layer without
		// such a child is drawn like "normal": its alpha is each child's. true: all is drawn
		public function renderBlended(target:BitmapData, m:Matrix, ct:ColorTransform):Boolean
		{
			if (blendMode == "layer")
				return renderLayered(target, m, ct);
			if (blendMode != "erase" && blendMode != "alpha")
				return false;
			if (!target.transparent || target == layerTarget)
				return true; // an opaque picture has no alpha to change
			if (this is Bitmap)
				return false; // one picture: Bitmap draws it with its mode
			if (!boundsMeasure(0, m.a, m.b, m.c, m.d, m.tx, m.ty))
				return true;
			groupPieces(target, m, ct, Math.max(0, Math.floor(measL)), Math.max(0, Math.floor(measT)),
				Math.min(target.width, Math.ceil(measR)), Math.min(target.height, Math.ceil(measB)), blendMode, false, false);
			return true;
		}

		public function renderLayered(target:BitmapData, m:Matrix, ct:ColorTransform):Boolean { return false; }

		// a "layer" whose cutting children lie in (l, t, r, b) of the target. Only that part needs the picture of its own: around it
		// the object is drawn straight, in four strips the GPU cuts out. A target whose drawing is not recorded: all in one picture
		protected function renderGroup(target:BitmapData, m:Matrix, ct:ColorTransform, l:Number, t:Number, r:Number, b:Number):void
		{
			var x0:int = Math.max(0, Math.floor(l)), y0:int = Math.max(0, Math.floor(t));
			var x1:int = Math.min(target.width, Math.ceil(r)), y1:int = Math.min(target.height, Math.ceil(b));
			if (x1 <= x0 || y1 <= y0) {
				renderTree(target, m, ct); // (what cuts is not to be seen)
				return;
			}
			if (NativePicture.clipBegin(target, x0, y0, x1 - x0, y1 - y0)) {
				groupPieces(target, m, ct, x0, y0, x1, y1, drawBlend(), true, false);
				NativePicture.clipEnd();
				groupStrip(target, m, ct, 0, 0, target.width, y0);
				groupStrip(target, m, ct, 0, y1, target.width, target.height);
				groupStrip(target, m, ct, 0, y0, x0, y1);
				groupStrip(target, m, ct, x1, y0, target.width, y1);
				return;
			}
			if (boundsMeasure(0, m.a, m.b, m.c, m.d, m.tx, m.ty))
				groupPieces(target, m, ct, Math.max(0, Math.floor(measL)), Math.max(0, Math.floor(measT)),
					Math.min(target.width, Math.ceil(measR)), Math.min(target.height, Math.ceil(measB)), drawBlend(), false, false);
		}

		private function groupStrip(target:BitmapData, m:Matrix, ct:ColorTransform, x0:int, y0:int, x1:int, y1:int):void
		{
			if (x1 > x0 && y1 > y0 && NativePicture.clipBegin(target, x0, y0, x1 - x0, y1 - y0)) {
				renderTree(target, m, ct);
				NativePicture.clipEnd();
			}
		}

		// the object put together in pictures of its own, each as large as a GPU surface may be, and drawn with the mode. over: a
		// clip cuts it to its place, and a pixel more all round keeps the edges of the pieces whole at any scale. alone: its own drawing
		// without its children (drawContent)
		private function groupPieces(target:BitmapData, m:Matrix, ct:ColorTransform, x0:int, y0:int, x1:int, y1:int, mode:String, over:Boolean, alone:Boolean):void
		{
			var more:int = over ? 1 : 0;
			for (var y:int = y0; y < y1; y += CLIP_PIECE_H) {
				for (var x:int = x0; x < x1; x += CLIP_PIECE_W) {
					var sw:int = Math.min(CLIP_PIECE_W, x1 - x), sh:int = Math.min(CLIP_PIECE_H, y1 - y);
					var px:int = x - more, py:int = y - more, pw:int = sw + 2 * more, ph:int = sh + 2 * more;
					var own:BitmapData = GraphicsRaster.maskLayer(target, pw, ph);
					var onGpu:Boolean = own != null;
					if (!onGpu) {
						own = layerOf(pw, ph);
						own.fillRect(new Rectangle(0, 0, pw, ph), 0);
					}
					var above:String = blendFromAbove, done:DisplayObject = blendDone;
					blendFromAbove = null;
					blendDone = this;
					var place:Matrix = new Matrix(m.a, m.b, m.c, m.d, m.tx - px, m.ty - py);
					var stepOut:int = _filterStep;
					if (target == layerTarget)
						_filterStep = 1; // (the stage's own pixels: a filter in here is one on the stage)
					if (alone)
						drawContent(own, place, null);
					else
						renderTree(own, place, null);
					_filterStep = stepOut;
					blendFromAbove = above;
					blendDone = done;
					var cut:Boolean = over && (x > x0 || y > y0 || x + sw < x1 || y + sh < y1) &&
						NativePicture.clipBegin(target, x, y, sw, sh);
					target.draw(own, new Matrix(1, 0, 0, 1, px, py), ct, mode, new Rectangle(px, py, pw, ph), false);
					if (cut)
						NativePicture.clipEnd();
					if (onGpu)
						GraphicsRaster.maskDone(own);
				}
			}
		}

		// ADAPTATION: a Shader as the blend mode (Pixel Bender) is not run on the console and there is
		// no blendShader getter: the value is dropped; it draws as BlendMode.NORMAL.
		public function set blendShader(value:Shader):void { blendMode = "shader"; }
		// the filters as they were when they were set. Flash gives and takes copies: a filter that is changed afterwards, or a list that
		// is, shows only when it is set again (OpenFL's test_filters and test_cacheAsBitmap, which Adobe AIR runs as well)
		public var ownFilters:Array = [];

		public function get filters():Array { return copyFilters(ownFilters); }

		public function set filters(value:Array):void { ownFilters = value == null ? [] : copyFilters(value); }

		private static function copyFilters(from:Array):Array
		{
			var out:Array = [];
			for (var i:int = 0; i < from.length; i++) {
				var f:BitmapFilter = from[i] as BitmapFilter;
				out.push(f != null ? f.clone() : from[i]);
			}
			return out;
		}

		public var scrollRect:Rectangle;
		public var opaqueBackground:Object;
		public var accessibilityProperties:Object;
		public var z:Number = 0;
		public var scaleZ:Number = 1;
		public var rotationX:Number = 0;
		public var rotationY:Number = 0;
		public var rotationZ:Number = 0;
		public var scale9Grid:Rectangle;

		// the object's own drawing as it is shown: with a scale9Grid its corners keep their size and its edges stretch one way
		// only, however the object is scaled (its parents' scales still count). Not for a mask or a turned object, as in Flash
		// (OpenFL's CairoGraphics). ADAPTATION: a picture that came from a SWF's library is stretched whole, and so is a
		// bitmap or a gradient that fills the drawing
		protected final function sliced(g:Graphics):Graphics
		{
			if (scale9Grid == null || (scaleX == 1 && scaleY == 1) || scaleX == 0 || scaleY == 0 || Math.abs(_rotation) >= 0.02 || isMaskObject())
				return g;
			return g.slicedFor(scale9Grid, scaleX, scaleY);
		}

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
			return nativeStage();
		}

		// the same for the library itself: a game's class may have a `stage` of its own, which Flash Player never asks (T_OwnStageGetter)
		public final function nativeStage():Stage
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
			// (what a Loader loaded is the root of all that is in it, on the stage or not)
			while (o.loadedBy == null && o._parent != null && !(o._parent is Stage))
				o = o._parent;
			return o._parent != null || o.loadedBy != null ? o : null;
		}

		public function get rotation():Number
		{
			return _rotation;
		}

		public function set rotation(value:Number):void
		{
			turn(value);
		}

		private function turn(value:Number):void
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
			_rootScale = s;
			renderTree(target, _rootMx, null);
			_rootScale = 1;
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
			if (point == null)
				throw new TypeError("Error #2007: Parameter point must be non-null.", 2007);
			concatenatedNow();
			return new Point(cA * point.x + cC * point.y + cX, cB * point.x + cD * point.y + cY);
		}

		public function globalToLocal(point:Point):Point
		{
			if (point == null)
				throw new TypeError("Error #2007: Parameter point must be non-null.", 2007);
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

		// the corners of what addBounds counts through the matrix, added to a container's outline (DisplayObjectContainer.outline)
		public function addPoints(to:Vector.<Number>, a:Number, b:Number, c:Number, d:Number, tx:Number, ty:Number):void
		{
			if (contentBox())
				GraphicsRaster.pointsCorners(to, boxL, boxT, boxR, boxB, a, b, c, d, tx, ty);
		}

		public function addPointsAsChild(to:Vector.<Number>, a:Number, b:Number, c:Number, d:Number, tx:Number, ty:Number):void
		{
			localNow();
			var la:Number = lA, lb:Number = lB, lc:Number = lC, ld:Number = lD;
			addPoints(to, la * a + lb * c, la * b + lb * d, lc * a + ld * c, lc * b + ld * d, x * a + y * c + tx, x * b + y * d + ty);
		}

		// an outline through the matrix, added to the bounds
		protected static function accOutline(points:Vector.<Number>, a:Number, b:Number, c:Number, d:Number, tx:Number, ty:Number):void
		{
			if (!GraphicsRaster.pointsBox(points, a, b, c, d, tx, ty))
				return;
			accPoint(GraphicsRaster.boxL(), GraphicsRaster.boxT());
			accPoint(GraphicsRaster.boxR(), GraphicsRaster.boxB());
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

		// boundsMeasure for the game: with Flash's numbers for the lines (Graphics.asked)
		private function askedMeasure(how:int, a:Number, b:Number, c:Number, d:Number, tx:Number, ty:Number):Boolean
		{
			Graphics.asked = true;
			var ok:Boolean = boundsMeasure(how, a, b, c, d, tx, ty);
			Graphics.asked = false;
			return ok;
		}

		public function getBounds(targetCoordinateSpace:DisplayObject):Rectangle
		{
			// null is the object's own space, as itself (Ruffle: the object when the argument is not one). It was
			// the stage's space (code scan KS-66)
			var ok:Boolean;
			if (targetCoordinateSpace == null || targetCoordinateSpace == this) {
				ok = askedMeasure(0, 1, 0, 0, 1, 0, 0);
			} else {
				concatenatedNow();
				var a:Number = cA, b:Number = cB, c:Number = cC, d:Number = cD, tx:Number = cX, ty:Number = cY;
				targetCoordinateSpace.concatenatedNow();
				invertInto(cA, cB, cC, cD, cX, cY);
				var ia:Number = iA, ib:Number = iB, ic:Number = iC, id:Number = iD, itx:Number = iX, ity:Number = iY;
				ok = askedMeasure(0, a * ia + b * ic, a * ib + b * id,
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
			return askedMeasure(2, 0, 0, 0, 0, 0, 0) ? measR - measL : 0;
		}

		public function set width(value:Number):void
		{
			var w:Number = width;
			if (w != 0 && scaleX != 0) {
				scaleX = value / (w / scaleX);
			} else if (scaleX == 0 && !_skew && _rotation == 0 && askedMeasure(0, 1, 0, 0, 1, 0, 0) && measR != measL) {
				// scaleX 0: the width comes from the unscaled bounds, as in Flash (Ruffle comparison RF-24); it did nothing
				scaleX = value / (measR - measL);
			} else if (!askedMeasure(0, 1, 0, 0, 1, 0, 0)) {
				scaleX = scaleY = 0; // nothing to measure: gone, also what is put in later (Flash Player 32, T_SizeOfEmpty)
			}
		}

		public function get height():Number
		{
			return askedMeasure(2, 0, 0, 0, 0, 0, 0) ? measB - measT : 0;
		}

		public function set height(value:Number):void
		{
			var h:Number = height;
			if (h != 0 && scaleY != 0) {
				scaleY = value / (h / scaleY);
			} else if (scaleY == 0 && !_skew && _rotation == 0 && askedMeasure(0, 1, 0, 0, 1, 0, 0) && measB != measT) {
				// scaleY 0: the height comes from the unscaled bounds, as in Flash (Ruffle comparison RF-24); it did nothing
				scaleY = value / (measB - measT);
			} else if (!askedMeasure(0, 1, 0, 0, 1, 0, 0)) {
				scaleX = scaleY = 0; // nothing to measure: gone, also what is put in later (Flash Player 32, T_SizeOfEmpty)
			}
		}

		protected static var hitLocalX:Number, hitLocalY:Number;
		protected static var textAsBox:Boolean = false; // SimpleButton asks where its hit area is: a StaticText is its whole box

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
			if (!isFinite(x) || !isFinite(y))
				return false; // no place touches nothing (Super Mario 63's title: its Star Coins ask where a missing player is)
			if (shapeFlag) {
				// (the shapes of what is in no display list are never hit, nor the Stage's own: Flash Player 32, T_HitOffStage)
				var top:Stage = nativeStage();
				return top != null && top != this && hitShapeAt(x, y);
			}
			concatenatedNow();
			return boundsMeasure(0, cA, cB, cC, cD, cX, cY) &&
				x >= measL && x <= measR && y >= measT && y <= measB;
		}

		// Flash asks for a whole Stage pixel, half to the even one, and a point on an edge is in on the right and top ones, out on the left
		// and bottom ones: an eighth of a pixel left and down of it gives both. Flash Player 32 does so for a drawing, its holes, a
		// SWF's shape and a Bitmap, scaled or not (T_HitHoleEdge). For a clip of an AS2 movie too (avm1.c clip_hit)
		public function hitShapeAt(x:Number, y:Number):Boolean
		{
			return isFinite(x) && isFinite(y) && hitShape(wholePixel(x) - 0.125, wholePixel(y) + 0.125);
		}

		// the shape at a stage point as it is, inside the mask
		internal function hitShape(x:Number, y:Number):Boolean
		{
			return (_mask == null || _mask.hitShape(x, y)) && stageToLocalXY(x, y) && hitTestLocal(hitLocalX, hitLocalY);
		}

		private static function wholePixel(v:Number):Number
		{
			v = Math.floor(v * 20) / 20; // (twips)
			var down:Number = Math.floor(v), part:Number = v - down;
			return part > 0.5 || (part == 0.5 && down % 2 != 0) ? down + 1 : down;
		}

		// getObjectsUnderPoint, from the top down: what is above gives its matrix, and nothing inside an object is looked at when the point
		// is not in that object's box. (Each object went up to the stage for its own matrix, whatever the point: Battle Panic asks in
		// every frame of a battle, half of its 30 ms: Azahar, 2026-12-24, T_UnderPoint)
		internal function underHere(out:Array, x:Number, y:Number):void
		{
			concatenatedNow();
			underChildren(out, x, y, cA, cB, cC, cD, cX, cY);
		}

		internal function underChildren(out:Array, x:Number, y:Number, a:Number, b:Number, c:Number, d:Number, tx:Number, ty:Number):void
		{
		}

		private static const NEAR:Number = 0.1; // (the last digits of the box of all are not those of one inside it)
		internal function underInto(out:Array, x:Number, y:Number, a:Number, b:Number, c:Number, d:Number, tx:Number, ty:Number):void
		{
			localNow();
			var la:Number = lA, lb:Number = lB, lc:Number = lC, ld:Number = lD;
			var na:Number = la * a + lb * c, nb:Number = la * b + lb * d, nc:Number = lc * a + ld * c, nd:Number = lc * b + ld * d;
			var nx:Number = this.x * a + this.y * c + tx, ny:Number = this.x * b + this.y * d + ty;
			if (!boundsMeasure(0, na, nb, nc, nd, nx, ny) || x < measL - NEAR || x >= measR + NEAR || y < measT - NEAR || y >= measB + NEAR)
				return;
			if (x >= measL && x < measR && y >= measT && y < measB)
				out.push(this);
			underChildren(out, x, y, na, nb, nc, nd, nx, ny);
		}

		// What the mouse goes to (DisplayObjectContainer.mouseTargetAt): the same as
		// hitTestPoint, except where the mouse's area is not what is drawn -- a SimpleButton's
		// is its hitTestState (Flash: mouse picking and hitTestPoint differ there).
		public function mouseHitTest(x:Number, y:Number):Boolean
		{
			return hitTestPoint(x, y);
		}

		// a StaticText's characters (TextSnapshot), null for anything else
		public function staticText():String
		{
			return null;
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
		// picture. ADAPTATION: the clip of a rotated object is the bounding box of its rectangle; a mask that is a translucent
		// picture of the asset step (SwfShape) or a text cuts by its alpha (Flash: all or nothing, asMask).
		// What is drawn now is a mask, and a mask is all or nothing in Flash unless it and what it cuts are both cached as bitmaps: how
		// transparent a fill or an object is does not count, nor that a child is invisible; lines cut nothing; a picture is its whole
		// box (Flash Player 32, T_MaskAllOrNothing). The ground of You Only Live Once is under a rectangle of alpha 0: it was gone
		// (2026-12-24)
		public static var asMask:Boolean = false;

		private function maskOnto(layer:BitmapData, m:Matrix):void
		{
			var was:Boolean = asMask;
			asMask = !(cacheAsBitmap && _mask.cacheAsBitmap);
			_mask.renderTree(layer, m, null);
			asMask = was;
		}

		public function renderClipped(target:BitmapData, m:Matrix, ct:ColorTransform):void
		{
			keepsLayers();
			// where it can be seen, on the target. The cheap questions come first and make no Arrays: the comic page of Icarus
			// Needs is 41 masked panels wide, of which a few are on the screen (12.7 ms a frame in Azahar, 2026-12-22)
			var l:Number = 0, t:Number = 0, r:Number = target.width, bo:Number = target.height;
			var cx:Number = m.tx, cy:Number = m.ty;
			var ka:Number = 1, kb:Number = 0, kc:Number = 0, kd:Number = 1, kx:Number = 0, ky:Number = 0;
			var upright:Boolean = true; // all that cuts it is an upright filled rectangle
			if (scrollRect != null) {
				upright = m.b == 0 && m.c == 0;
				cx = -scrollRect.x * m.a + -scrollRect.y * m.c + m.tx;
				cy = -scrollRect.x * m.b + -scrollRect.y * m.d + m.ty;
				throughRect(0, 0, scrollRect.width, scrollRect.height, m.a, m.b, m.c, m.d, m.tx, m.ty);
				l = Math.max(l, measL), t = Math.max(t, measT), r = Math.min(r, measR), bo = Math.min(bo, measB);
			}
			if (_mask != null) {
				// the stage -> target transform, then the mask where it is on the stage
				concatenatedNow();
				invertInto(cA, cB, cC, cD, cX, cY);
				var sa:Number = iA * m.a + iB * m.c, sb:Number = iA * m.b + iB * m.d;
				var sc:Number = iC * m.a + iD * m.c, sd:Number = iC * m.b + iD * m.d;
				var sx:Number = iX * m.a + iY * m.c + m.tx, sy:Number = iX * m.b + iY * m.d + m.ty;
				_mask.concatenatedNow();
				ka = cA * sa + cB * sc, kb = cA * sb + cB * sd, kc = cC * sa + cD * sc, kd = cC * sb + cD * sd;
				kx = cX * sa + cY * sc + sx, ky = cX * sb + cY * sd + sy;
				// (Flash: how transparent a mask is counts only when both are cached as bitmaps. The room of Every day the same
				// dream, under a mask of 91 %, was 9 % too dark)
				var solid:Array = kb != 0 || kc != 0 || (cacheAsBitmap && _mask.cacheAsBitmap) ? null : _mask.solidRect();
				if (solid != null) {
					throughRect(solid[0], solid[1], solid[2], solid[3], ka, kb, kc, kd, kx, ky);
				} else {
					upright = false;
					if (!_mask.boundsMeasure(0, ka, kb, kc, kd, kx, ky))
						return;
				}
				l = Math.max(l, measL), t = Math.max(t, measT), r = Math.min(r, measR), bo = Math.min(bo, measB);
			}
			if (!(r > l && bo > t))
				return;
			// an upright rectangle: the GPU cuts to it by itself, no layers (NativePicture.clipBegin)
			if (upright && NativePicture.clipBegin(target, l, t, r - l, bo - t)) {
				renderTree(target, scrollRect == null ? m : new Matrix(m.a, m.b, m.c, m.d, cx, cy), ct);
				NativePicture.clipEnd();
				return;
			}
			if (scrollRect == null) {
				if (!boundsMeasure(0, m.a, m.b, m.c, m.d, m.tx, m.ty))
					return;
				_reachX = _reachY = 0;
				filterReach(0, 0); // (and what the filters in it paint around it)
				l = Math.max(l, measL - _reachX), t = Math.max(t, measT - _reachY);
				r = Math.min(r, measR + _reachX), bo = Math.min(bo, measB + _reachY);
			}
			var x0:int = Math.floor(l), y0:int = Math.floor(t), x1:int = Math.ceil(r), y1:int = Math.ceil(bo);
			if (x1 <= x0 || y1 <= y0)
				return;
			var w:int = x1 - x0, h:int = y1 - y0;
			var cm:Array = [m.a, m.b, m.c, m.d, cx, cy];
			var maskM:Array = _mask == null ? null : [ka, kb, kc, kd, kx, ky];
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
			if (_mask != null && w * h >= CLIP_GPU_MIN && (_clipStill < CLIP_STILL || w * h > CACHE_MAX_PIXELS)) { // (too large to be kept: it would be made on the CPU at every draw)
				if (clipAsShown(target, cm, maskM, ct, x0, y0, w, h) || clipOnGpu(target, cm, maskM, ct, x0, y0, w, h))
					return;
			}
			// too large to be kept, and no room on the GPU: piece by piece here too. Three pictures as large as the stage at once were
			// 5.6 MB, and the end of Battle Panic's first battle (Azahar, 64 MB, 2026-12-24)
			if (_mask != null && w * h > CACHE_MAX_PIXELS) {
				for (var y:int = 0; y < h; y += CLIP_PIECE_H) {
					for (var x:int = 0; x < w; x += CLIP_PIECE_W)
						clipPieceOnCpu(target, cm, maskM, ct, x0 + x, y0 + y, Math.min(CLIP_PIECE_W, w - x), Math.min(CLIP_PIECE_H, h - y));
				}
				return;
			}
			var cutsWere:int = _cuts;
			var recorded:Boolean = target == layerTarget || NativePicture.recorded(target); // (a command reads the pixels later: no layer that is free again at once)
			var content:BitmapData = _mask != null ? cutLayer(w, h) : layerOf(w, h);
			NativePicture.keepBegin();
			content.fillRect(area, 0);
			renderTree(content, new Matrix(cm[0], cm[1], cm[2], cm[3], cm[4] - x0, cm[5] - y0), ct);
			var shown:BitmapData = content;
			if (_mask != null) {
				var maskLayer:BitmapData = cutLayer(w, h);
				maskLayer.fillRect(area, 0);
				maskOnto(maskLayer, new Matrix(maskM[0], maskM[1], maskM[2], maskM[3], maskM[4] - x0, maskM[5] - y0));
				// kept (not twice in a frame: a recorded command still reads the pixels). A bitmap a little larger does: what
				// moves under a mask changes its size by a few pixels from one picture to the next
				if (key == key && w * h <= CACHE_MAX_PIXELS && _clipFrame != layerFrame) {
					if (_clipBd == null || _clipBd.width < w || _clipBd.height < h || _clipBd.width * _clipBd.height > 2 * w * h + 4096)
						_clipBd = new BitmapData(w, h, true, 0);
					shown = _clipBd;
					_clipMade = key;
					_clipFrame = layerFrame;
				} else {
					shown = recorded ? layerOf(w, h) : cutLayer(w, h);
				}
				// (into a picture of the program's: all of it cleared, so that it is a new one and need not be painted before somebody
				// looks at it, flash/bitmap_recipe.h)
				shown.fillRect(recorded ? new Rectangle(0, 0, w + 1, h + 1) : new Rectangle(0, 0, shown.width, shown.height), 0);
				shown.copyPixels(content, area, origin, maskLayer, origin, false);
				NativePicture.keepEnd(4, w * h, 1);
				_cuts = cutsWere;
				showClip(target, shown, x0, y0, w, h);
				return;
			}
			NativePicture.keepEnd(4, w * h, 0);
			target.copyPixels(shown, area, new Point(x0, y0), null, null, true);
		}

		// the bounds of (x0, y0)-(x1, y1) through a matrix, into measL..measB
		private static function throughRect(x0:Number, y0:Number, x1:Number, y1:Number, a:Number, b:Number, c:Number, d:Number, tx:Number, ty:Number):void
		{
			var ax:Number = a * x0, bx:Number = a * x1, ay:Number = c * y0, by:Number = c * y1;
			measL = Math.min(ax, bx) + Math.min(ay, by) + tx, measR = Math.max(ax, bx) + Math.max(ay, by) + tx;
			ax = b * x0, bx = b * x1, ay = d * y0, by = d * y1;
			measT = Math.min(ax, bx) + Math.min(ay, by) + ty, measB = Math.max(ax, bx) + Math.max(ay, by) + ty;
		}

		private static function straight(m:Array):Boolean { return m[1] == 0 && m[2] == 0; }

		// the filled rectangle that all of a mask is, through m (its corners upright), or null: it is anything else
		private static function solidThrough(o:DisplayObject, m:Array):Array
		{
			var r:Array = straight(m) ? o.solidRect() : null;
			return r == null ? null : rectThrough(r[0], r[1], r[2] - r[0], r[3] - r[1], m);
		}

		// [left, top, right, bottom] when all the object draws is one evenly filled upright rectangle of its own space, else null
		public function solidRect():Array
		{
			return null;
		}

		// the same in its parent's space, for a mask made of objects: nothing about the object may change the picture
		public function solidInParent():Array
		{
			if (_mask != null || scrollRect != null || (ownFilters != null && ownFilters.length > 0))
				return null;
			return solidThrough(this, localMatrix());
		}

		// THE MASKED PICTURE AS LARGE AS THE SCREEN SHOWS IT, in one piece whose pixels are the screen's. Happy Wheels' stage is 900x500, the
		// screen shows it in 400x222: its menu comes in under a moving mask, and two layers of the stage's size (four pieces each)
		// had no room in video memory; ten frames in a row took 1.1 s each on the CPU (Azahar, 64 MB, 2026-12-24). A large one that finds no
		// surface is made on the CPU at this size too. False: nothing is drawn (the target is no stage shown smaller; @mask_shown)
		private function clipAsShown(target:BitmapData, cm:Array, maskM:Array, ct:ColorTransform, x0:int, y0:int, w:int, h:int):Boolean
		{
			var s:Number = target == layerTarget ? GraphicsRaster.shownScale() : 1;
			if (s > 0.8)
				return false;
			// (one of the screen's pixels more on every side: the smoothing reads half of it)
			var px:int = Math.floor(x0 * s) - 1, py:int = Math.floor(y0 * s) - 1;
			var pw:int = Math.ceil((x0 + w) * s) + 1 - px, ph:int = Math.ceil((y0 + h) * s) + 1 - py;
			if (pw > CLIP_PIECE_W + 2 || ph > CLIP_PIECE_H + 2)
				return false;
			var below:BitmapData = GraphicsRaster.maskLayer(target, pw, ph);
			var above:BitmapData = below != null ? GraphicsRaster.maskLayer(target, pw, ph) : null;
			var gpu:Boolean = above != null;
			var area:Rectangle = new Rectangle(0, 0, pw, ph);
			if (!gpu) {
				if (below != null)
					GraphicsRaster.maskDone(below);
				if (w * h <= CACHE_MAX_PIXELS)
					return false; // (made once and kept: renderClipped)
				below = cutLayer(pw, ph), above = cutLayer(pw, ph);
				below.fillRect(area, 0);
				above.fillRect(area, 0);
			}
			renderTree(below, new Matrix(cm[0] * s, cm[1] * s, cm[2] * s, cm[3] * s, cm[4] * s - px, cm[5] * s - py), ct);
			maskOnto(above, new Matrix(maskM[0] * s, maskM[1] * s, maskM[2] * s, maskM[3] * s, maskM[4] * s - px, maskM[5] * s - py));
			var shown:BitmapData = below;
			if (gpu) {
				below.draw(above, null, null, "alpha", area, false);
				GraphicsRaster.maskDone(above); // (only below is shown: the next mask draws its shape here)
			} else {
				shown = layerOf(pw, ph);
				shown.fillRect(new Rectangle(0, 0, pw + 1, ph + 1), 0);
				shown.copyPixels(below, area, new Point(0, 0), above, new Point(0, 0), false);
				_cuts -= 2;
			}
			target.draw(shown, new Matrix(1 / s, 0, 0, 1 / s, px / s, py / s), null, null, new Rectangle(x0, y0, w, h), true);
			return true;
		}

		// The masked picture (w x h at (x0, y0) of the target) put together on GPU surfaces. One larger than a surface may be
		// goes in pieces, each with a pixel more on every side that has a neighbour: showClip's smoothing reads half of it
		// (Bloons' title is 424 x 267 pixels under a mask: 260 ms a frame on the CPU, Azahar, 2026-12-22; @mask_still).
		// False: no surface for the first piece, nothing is drawn
		private static const CLIP_PIECE_W:int = 510;
		private static const CLIP_PIECE_H:int = 254;

		private function clipOnGpu(target:BitmapData, cm:Array, maskM:Array, ct:ColorTransform, x0:int, y0:int, w:int, h:int):Boolean
		{
			for (var y:int = 0; y < h; y += CLIP_PIECE_H) {
				for (var x:int = 0; x < w; x += CLIP_PIECE_W) {
					var sw:int = Math.min(CLIP_PIECE_W, w - x), sh:int = Math.min(CLIP_PIECE_H, h - y);
					var l:int = x > 0 ? 1 : 0, t:int = y > 0 ? 1 : 0;
					// (one more pixel at the right and below)
					var pw:int = l + sw + 1, ph:int = t + sh + 1;
					var below:BitmapData = GraphicsRaster.maskLayer(target, pw, ph);
					var above:BitmapData = below != null ? GraphicsRaster.maskLayer(target, pw, ph) : null;
					if (above == null) {
						if (below != null)
							GraphicsRaster.maskDone(below);
						if (x == 0 && y == 0)
							return false;
						clipPieceOnCpu(target, cm, maskM, ct, x0 + x, y0 + y, sw, sh);
						continue;
					}
					var px:int = x0 + x - l, py:int = y0 + y - t;
					var stepOut:int = _filterStep;
					if (target == layerTarget)
						_filterStep = 1;
					renderTree(below, new Matrix(cm[0], cm[1], cm[2], cm[3], cm[4] - px, cm[5] - py), ct);
					maskOnto(above, new Matrix(maskM[0], maskM[1], maskM[2], maskM[3], maskM[4] - px, maskM[5] - py));
					_filterStep = stepOut;
					below.draw(above, null, null, "alpha", new Rectangle(0, 0, pw, ph), false);
					GraphicsRaster.maskDone(above); // (only below is shown: the next mask draws its shape here)
					target.draw(below, new Matrix(1, 0, 0, 1, px, py), null, null, new Rectangle(x0 + x, y0 + y, sw, sh), true);
				}
			}
			return true;
		}

		// (made with a pixel more on every side: the smoothing reads half of it, and the neighbour's edge shows no line)
		private function clipPieceOnCpu(target:BitmapData, cm:Array, maskM:Array, ct:ColorTransform, x1:int, y1:int, sw:int, sh:int):void
		{
			var x0:int = x1 - 1, y0:int = y1 - 1, w:int = sw + 2, h:int = sh + 2;
			var area:Rectangle = new Rectangle(0, 0, w, h), origin:Point = new Point(0, 0);
			var content:BitmapData = cutLayer(w, h), maskLayer:BitmapData = cutLayer(w, h), shown:BitmapData = layerOf(w, h);
			content.fillRect(area, 0);
			renderTree(content, new Matrix(cm[0], cm[1], cm[2], cm[3], cm[4] - x0, cm[5] - y0), ct);
			maskLayer.fillRect(area, 0);
			maskOnto(maskLayer, new Matrix(maskM[0], maskM[1], maskM[2], maskM[3], maskM[4] - x0, maskM[5] - y0));
			shown.fillRect(new Rectangle(0, 0, w + 1, h + 1), 0);
			shown.copyPixels(content, area, origin, maskLayer, origin, false);
			_cuts -= 2;
			target.draw(shown, new Matrix(1, 0, 0, 1, x0, y0), null, null, new Rectangle(x1, y1, sw, sh), true);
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
		private static const FILTER_WHOLE_MAX_PIXELS:int = 1024 * 768; // of a colour matrix alone (bigBlur)
		// a filtered picture as large as FILTER_MAX_PIXELS (a glowing panel or logo of 400 x 300) is kept across frames too:
		// it is one bitmap of the object's own, filtered once while its content, size and filters stay the same
		private static const FILTER_CACHE_MAX_PIXELS:int = FILTER_MAX_PIXELS;
		// under a changing scale (a menu sprite growing), a filtered picture of this many local pixels or more is
		// baked in its own space once and drawn with the matrix, until the scale differs from the bake by over 25%
		private static const FILTER_LOCAL_MIN_PIXELS:int = 64;
		private static var _ignoreSelfFilter:DisplayObject = null;
		private static var _flatSelf:Boolean = false;
		private var _filterBd:BitmapData;
		private static const FILTER_STILL:int = 8;
		private static const FILTER_AT_ONCE:int = 16384; // pixels: a smaller picture is filtered on the CPU when it is first seen
		private static const SHADOW_MAX_PIXELS:int = 40960;
		private static var _rootScale:Number = 1; // the stage's scale in renderRoot (filters are measured in the stage's pixels)
		private static var _filterMade:int = -1;
		private var _filterNowKey:Number = NaN; // the key of the last GPU filtering, and the layerFrame it came in
		private var _filterNowSince:int = 0;
		// the object's tree drawn without its filters, while its content and matrix stay the same (the filters then
		// run on a copy of this picture instead of drawing the tree again every frame)
		private var _filterSrcBd:BitmapData;
		private var _filterSrcKey:Number = NaN;
		private var _filterLocBd:BitmapData;
		private var _filterLocKey:Number = NaN;
		private var _filterLocSeen:Number = NaN;
		private var _filterLocScale:Number = 1;
		private var _filterLocBl:int = 0;
		private var _filterLocBt:int = 0;
		private var _filterLocPx:int = 0;
		private var _filterLocPy:int = 0;
		private var _filterLocW:int = 0;
		private var _filterLocH:int = 0;
		private var _filterKey:Number = NaN;
		private var _filterW:int = 0;
		private var _filterH:int = 0;
		private var _filterOffX:Number = 0;
		private var _filterOffY:Number = 0;
		private var _filterFrame:int = -1;

		// the scratch GPU surfaces the live filters of an object need, or -1 when its target or a filter has no GPU path
		private static function gpuFilterNeed(target:BitmapData, fl:Array, n:int):int
		{
			if (!(target == layerTarget || NativePicture.recorded(target)))
				return -1;
			var need:int = 0;
			for (var i:int = 0; i < n; i++) {
				var f:BitmapFilter = fl[i] as BitmapFilter;
				if (f != null && !f.isNoOp()) {
					var gs:int = f.gpuScratch();
					if (gs < 0)
						return -1;
					if (gs > need)
						need = gs;
				}
			}
			return need;
		}

		// the object into the picture its filters change: drawn as with the mode "normal". The mode is for what the filters make of it, on
		// what is below (drawFilteredPic, drawFilteredLocal), as in Flash (T_FilterBlend, 2026-12-24)
		private function renderAlone(to:BitmapData, m:Matrix):void
		{
			var above:String = blendFromAbove, done:DisplayObject = blendDone;
			blendFromAbove = null;
			blendDone = this;
			renderTree(to, m, null);
			blendFromAbove = above;
			blendDone = done;
		}

		public function renderFiltered(target:BitmapData, m:Matrix, ct:ColorTransform):void
		{
			keepsLayers();
			var fl:Array = ownFilters;
			var n:int = fl != null ? fl.length : 0;
			if (n == 0) {
				renderTree(target, m, ct);
				return;
			}
			var px:int = 0, py:int = 0;
			var fKey:Number = 0;
			var i:int, live:int = 0;
			var f:BitmapFilter;
			for (i = 0; i < n; i++) {
				f = fl[i] as BitmapFilter;
				if (f != null && !f.isNoOp()) {
					live++;
					px += f.padX();
					py += f.padY();
					fKey = f.filterKey(fKey);
				}
			}
			// a filter that leaves the picture as it is (a glow with no strength or alpha, an unsupported filter):
			// the object is drawn straight as without filters (the GPU path, and no filter cache to fill)
			if (live == 0) {
				renderTree(target, m, ct);
				return;
			}
			// what the children's filters paint outside of them is a part of the picture (the Dashkin's moon lost its glow, T_FilterReach)
			var ownX:int = px, ownY:int = py;
			_reachX = _reachY = 0;
			filterReach(0, 0);
			px = Math.min(BitmapFilter.REACH_MOST, Math.max(px, _reachX));
			py = Math.min(BitmapFilter.REACH_MOST, Math.max(py, _reachY));
			if (!boundsMeasure(0, m.a, m.b, m.c, m.d, m.tx, m.ty))
				return;
			// (so far only where the picture still is one of those made at full size)
			if ((px > 64 || py > 64) && (measR - measL + 2 * px + 2) * (measB - measT + 2 * py + 2) > FILTER_MAX_PIXELS) {
				px = Math.min(px, 64);
				py = Math.min(py, 64);
			}
			var kidX:int = Math.max(0, px - ownX), kidY:int = Math.max(0, py - ownY); // (the children's part of it)
			var ux0:int = Math.floor(measL) - px;
			var uy0:int = Math.floor(measT) - py;
			var ux1:int = Math.ceil(measR) + px;
			var uy1:int = Math.ceil(measB) + py;
			if (ux1 <= 0 || uy1 <= 0 || ux0 >= target.width || uy0 >= target.height)
				return;
			var w:int = ux1 - ux0, h:int = uy1 - uy0;
			var clipped:Boolean = false;
			var soft:int = live >= 2 && w * h >= 49152 && target == layerTarget && GraphicsRaster.shownScale() > 0 && GraphicsRaster.shownScale() <= 0.5 ?
				softStep(fl, n) : 1;
			if ((soft > 1 || w * h > FILTER_MAX_PIXELS) && bigBlur(target, m, ct, fl, n, ux0, uy0, ux1, uy1, px, py, fKey, soft))
				return;
			if (w * h > FILTER_MAX_PIXELS && _inStrips) { // (the strip's edge is not the picture's: never filtered up to it)
				renderWithShadow(target, m, ct, fl, n, live, fKey);
				return;
			}
			if (w * h > FILTER_MAX_PIXELS) {
				if (ux0 < 0) ux0 = 0;
				if (uy0 < 0) uy0 = 0;
				if (ux1 > target.width) ux1 = target.width;
				if (uy1 > target.height) uy1 = target.height;
				w = ux1 - ux0;
				h = uy1 - uy0;
				clipped = true;
				if (w <= 0 || h <= 0 || w * h > FILTER_MAX_PIXELS) {
					if (w > 0 && h > 0)
						renderWithShadow(target, m, ct, fl, n, live, fKey);
					return;
				}
			}
			// can the GPU surfaces take these filters on this target? (scratch surfaces needed, -1: CPU only)
			var gpuNeedNow:int = gpuFilterNeed(target, fl, n);
			// A single medium stage blur or a stack of glows can take several
			// frames to bake on the CPU. Keep the original sampling scale and
			// let the existing software path handle a refused surface.
			var singleBlur:Boolean = n == 1 && fl[0] is BlurFilter;
			// Large stacks already use bigBlur when suitable. A stack left at
			// full size needs all three surfaces in one 256-square bucket.
			var stageBlur:Boolean = gpuNeedNow > 0 && w * h >= 16384 && (singleBlur || (w <= PIECE_SMALL && h <= PIECE_SMALL)) &&
				onStage(target) && GraphicsRaster.shownScale() > 0 && GraphicsRaster.shownScale() <= 0.5;
			if (stageBlur) {
				for (var effect:int = 0; effect < n; effect++) {
					if (!(fl[effect] is BlurFilter) && !(fl[effect] is GlowFilter) &&
							!(fl[effect] is DropShadowFilter && n > 1)) {
						stageBlur = false;
						break;
					}
				}
			}
			// Compute a translation-invariant key (content + 2x2 matrix + filters) so moving or fading
			// filtered objects reuse _filterBd without re-running the filters.
			var key:Number = NaN;
			var srcKey:Number = NaN;
			var cux0:int = 0, cuy0:int = 0, cw:int = 0, ch:int = 0;
			var sox:Number = 0, soy:Number = 0;
			var bad:Boolean = false;
			var wasBad:Boolean = sigBad;
			var wasIgn:DisplayObject = _ignoreSelfFilter;
			sigBad = false;
			_ignoreSelfFilter = this;
			var contentKey:Number = sigOf(13.7);
			bad = sigBad;
			sigBad = wasBad;
			_ignoreSelfFilter = wasIgn;
			if (!bad) {
				// For unclipped objects, use a translation-invariant key so moving/fading reuses _filterBd.
				// For clipped objects (e.g. a wide HUD TextField wider than the stage), include the clipped
				// screen rect (ux0, uy0, w, h) so a static clipped overlay caches once instead of re-filtering every frame.
				key = (((fKey * 0.97 + m.a * 7.1 + m.b * 11.3 + m.c * 13.7 + m.d * 17.9) * 0.97 + contentKey) * 0.97 + px * 2.3 + py * 2.9);
				if (clipped) {
					key = (((key * 0.97 + ux0 * 3.1) * 0.97 + uy0 * 5.3) * 0.97 + w * 7.1) * 0.97 + h * 11.3;
				} else {
					cux0 = Math.floor(measL) - kidX;
					cuy0 = Math.floor(measT) - kidY;
					cw = Math.ceil(measR) + kidX - cux0;
					ch = Math.ceil(measB) + kidY - cuy0;
					if (cw > 0 && ch > 0 && cw * ch <= FILTER_CACHE_MAX_PIXELS) {
						sox = m.tx - cux0;
						soy = m.ty - cuy0;
						srcKey = (contentKey * 0.97 + m.a * 7.1) * 0.97 + m.b * 11.3;
						srcKey = (srcKey * 0.97 + m.c * 13.7) * 0.97 + m.d * 17.9;
						srcKey = (srcKey * 0.97 + sox * 1.31) * 0.97 + soy * 1.73;
						srcKey = (srcKey * 0.97 + cw * 3.7) * 0.97 + ch * 5.3;
					}
				}
			}
			if (_filterBd != null && _filterKey == key && _filterW == w && _filterH == h) {
				drawFilteredPic(target, _filterBd, m.tx - _filterOffX, m.ty - _filterOffY, w, h, ct);
				return;
			}
			// A filtered picture whose content and filters stay the same while its scale changes (a glowing logo
			// growing or shrinking on a menu): keep the filtered picture baked in its own space and draw it with
			// the object's matrix, instead of filtering the whole tree again every frame. The bake is made again
			// when the scale has changed by more than a quarter, so a long zoom is only a few bakes.
			var keepNow:Boolean = (key == key && w * h <= FILTER_CACHE_MAX_PIXELS && _filterFrame != layerFrame);
			var asked:Boolean = false, stillNow:Boolean = false; // (whether it has been the same for FILTER_STILL frames was asked, and is)
			if (!clipped && !bad) {
				// (a GPU-capable target takes the GPU surfaces below until the object, its own matrix aside, has been the
				// same for FILTER_STILL frames; then one object a frame is baked. Super Mario 63's file menu: buttons that
				// swing a little were filtered every frame, 2000 GPU commands)
				var sCur:Number = Math.sqrt(Math.abs(m.a * m.d - m.b * m.c));
				if (sCur > 0 && sCur == sCur) {
					var wasFlat:Boolean = _flatSelf;
					var wasFB:Boolean = sigBad;
					var wasFI:DisplayObject = _ignoreSelfFilter;
					sigBad = false;
					_flatSelf = true;
					_ignoreSelfFilter = this;
					var flatKey:Number = sigOf(17.3);
					var flatBad:Boolean = sigBad;
					sigBad = wasFB;
					_flatSelf = wasFlat;
					_ignoreSelfFilter = wasFI;
					if (!flatBad && boundsMeasure(0, 1, 0, 0, 1, 0, 0)) {
						var bl:int = Math.floor(measL), bt:int = Math.floor(measT);
						var bw0:int = Math.ceil(measR) - bl, bh0:int = Math.ceil(measB) - bt;
						if (bw0 > 0 && bh0 > 0) {
							var locKey:Number = ((((((flatKey * 0.97 + fKey) * 0.97 + bl * 3.1) * 0.97 + bt * 5.3) * 0.97 +
								bw0 * 7.1) * 0.97 + bh0 * 11.3) * 0.97 + px * 2.3) * 0.97 + py * 2.9;
							if (_filterLocBd != null && _filterLocKey == locKey &&
									sCur >= _filterLocScale * 0.8 && sCur <= _filterLocScale * 1.25) {
								drawFilteredLocal(target, m, ct);
								return;
							}
							// bake in local space only once this content + filter key was seen before: if it
							// changes every frame (animated filters, moving children), the normal path below
							// still keeps its cached source picture and filter buffer
							// Static filtered objects (seen twice with the same locKey) bake once into _filterLocBd
							// even when GPU surface filters are active, avoiding re-running multi-pass GPU filters every frame.
							var mayBake:Boolean = true;
							if (gpuNeedNow >= 0) {
								if (_filterNowKey != locKey) {
									_filterNowKey = locKey;
									_filterNowSince = layerFrame;
								}
								mayBake = !stageBlur && layerFrame - _filterNowSince >= FILTER_STILL && _filterMade != layerFrame;
								if (mayBake)
									_filterMade = layerFrame;
								asked = true;
								stillNow = mayBake;
							}
							if (mayBake && bw0 * bh0 >= FILTER_LOCAL_MIN_PIXELS) {
								if ((_filterLocBd != null && _filterLocKey == locKey) || _filterLocSeen == locKey || gpuNeedNow >= 0) {
									_filterLocSeen = locKey;
									var sBake:Number = sCur;
									var bw:int = Math.ceil(bw0 * sBake) + 2 * px;
									var bh:int = Math.ceil(bh0 * sBake) + 2 * py;
									if (bw > 0 && bh > 0 && bw * bh <= FILTER_MAX_PIXELS) {
										var locArea:Rectangle = new Rectangle(0, 0, bw, bh);
										var locOrigin:Point = new Point(0, 0);
										if (_filterLocBd == null || _filterLocBd.width != bw || _filterLocBd.height != bh)
											_filterLocBd = new BitmapData(bw, bh, true, 0);
										_filterLocBd.fillRect(locArea, 0);
										var lAlpha:Number = alpha;
										var lCt:Array = _ct;
										alpha = 1;
										_ct = null;
										NativePicture.keepBegin();
										renderAlone(_filterLocBd, new Matrix(sBake, 0, 0, sBake, px - bl * sBake, py - bt * sBake));
										alpha = lAlpha;
										_ct = lCt;
										for (i = 0; i < n; i++) {
											f = fl[i] as BitmapFilter;
											if (f != null && !f.isNoOp())
												f.applyTo(_filterLocBd, _filterLocBd, locArea, locOrigin);
										}
										NativePicture.keepEnd(1, bw * bh, n);
										_filterLocKey = locKey;
										_filterLocScale = sBake;
										_filterLocBl = bl;
										_filterLocBt = bt;
										_filterLocPx = px;
										_filterLocPy = py;
										_filterLocW = bw;
										_filterLocH = bh;
										drawFilteredLocal(target, m, ct);
										return;
									}
								} else {
									_filterLocSeen = locKey;
								}
							}
						}
					}
				}
			}
			// GPU path (prototype): changing filters of a recorded target run as commands on GPU surfaces. A small
			// picture with a computable key builds its usual CPU cache at once (`_filterBd`), as on the CPU path; a larger one
			// when it has stayed the same for FILTER_STILL frames, one object a frame: a cartoon has a new object in every
			// frame, and each made its cache once (16 ms a frame for 306x134: littleFoot, Azahar, 2026-12-31, @new_filter)
			var gpuOk:Boolean = gpuNeedNow >= 0;
			if (gpuOk && !stageBlur && key == key && _filterBd == null && keepNow && w * h < FILTER_AT_ONCE)
				gpuOk = false;
			if (gpuOk && !stageBlur && keepNow && asked) {
				if (stillNow)
					gpuOk = false;
			} else if (gpuOk && !stageBlur && keepNow) {
				if (_filterNowKey != key) {
					_filterNowKey = key;
					_filterNowSince = layerFrame;
				} else if (layerFrame - _filterNowSince >= FILTER_STILL && _filterMade != layerFrame) {
					_filterMade = layerFrame;
					gpuOk = false;
				}
			}
			if (gpuOk && renderFilteredGpu(target, m, ct, fl, n, ux0, uy0, w, h, px, py, gpuNeedNow > 0 ? gpuNeedNow : 0))
				return;
			var offX:Number = m.tx - ux0;
			var offY:Number = m.ty - uy0;
			var area:Rectangle = new Rectangle(0, 0, w, h);
			var origin:Point = new Point(0, 0);
			var buf:BitmapData;
			var loose:Boolean = false;
			var keep:Boolean = (key == key && w * h <= FILTER_CACHE_MAX_PIXELS && _filterFrame != layerFrame);
			if (keep) {
				if (_filterBd == null || _filterBd.width < w || _filterBd.height < h || _filterBd.width * _filterBd.height > 2 * w * h + 4096)
					_filterBd = new BitmapData(w, h, true, 0);
				buf = _filterBd;
			} else {
				// (into a bitmap of the program: its pixels are used at once, so a layer just as large, free again below. The next of the
				// frame's layers may be far larger and on the GPU: Hack Slash Crawl draws the glowing parts of its creatures into a sheet,
				// 64x58 pixels took a layer of 600x119 that was read back for each, 9 ms: Azahar, 2026-12-24, T_FilterLoose)
				loose = target != layerTarget && !NativePicture.recorded(target);
				buf = loose ? cutLayer(w, h) : layerOf(w, h);
			}
			buf.fillRect(area, 0);
			// Render the object's tree with its own transform (excluding outer ct, which is applied when
			// drawing the filtered bitmap onto target). Temporarily pass ct=null so alpha/tint don't bust cache.
			var savedAlpha:Number = alpha;
			var savedCt:Array = _ct;
			alpha = 1;
			_ct = null;
			if (srcKey == srcKey && (_filterSrcKey == srcKey || NativePicture.roomFor(cw, ch))) {
				if (_filterSrcBd == null || _filterSrcBd.width < cw || _filterSrcBd.height < ch ||
						_filterSrcBd.width * _filterSrcBd.height > 2 * cw * ch + 4096)
					_filterSrcBd = new BitmapData(cw, ch, true, 0);
				if (_filterSrcKey != srcKey) {
					_filterSrcBd.fillRect(new Rectangle(0, 0, cw, ch), 0);
					renderAlone(_filterSrcBd, new Matrix(m.a, m.b, m.c, m.d, sox, soy));
					_filterSrcKey = srcKey;
				}
				buf.copyPixels(_filterSrcBd, new Rectangle(0, 0, cw, ch), new Point(px - kidX, py - kidY), null, null, true);
			} else {
				renderAlone(buf, new Matrix(m.a, m.b, m.c, m.d, offX, offY));
			}
			alpha = savedAlpha;
			_ct = savedCt;
			for (i = 0; i < n; i++) {
				f = fl[i] as BitmapFilter;
				if (f != null && !f.isNoOp()) {
					f.applyTo(buf, buf, area, origin);
				}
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
			if (loose)
				_cuts--;
		}

		// The filters on GPU surfaces (GraphicsRaster.filterLayer). An area wider or higher than a surface may be, or one
		// that would need surfaces of 512x512 (three of them are 3 MB of the console's 6 MB of video memory), goes in
		// pieces of 512x256 one after another in the same surfaces: each is drawn with the filters' reach around it, and
		// only its own part is shown. Big Pixel Racing's outline around its cars is 427x348 to 640x163: on the CPU it was
		// 55 to 112 ms a frame (Azahar, 2026-12-22; @gfx_filter_pieces). False: no surfaces, the CPU draws it
		private static const PIECE_W:int = 512;
		private static const PIECE_H:int = 256;
		private static const PIECE_SMALL:int = 256;
		private static const SMALL_FRAMES:int = 60;
		private static var _smallPieces:int = 0; // 1: pieces of PIECE_SMALL until the layerFrame _smallUntil
		private static var _smallUntil:int = 0;
		private static var _filterStep:int = 0; // pixels of the stage for one of the filter layer that is drawn into now; 0: none, or not known

		// what is drawn into target is on the stage in this frame: straight, or in the layer of a filter or a mask there (@blur_nested)
		private static function onStage(target:BitmapData):Boolean { return target == layerTarget || _filterStep > 0; }

		private function renderFilteredGpu(target:BitmapData, m:Matrix, ct:ColorTransform, fl:Array, n:int,
			ux0:int, uy0:int, w:int, h:int, px:int, py:int, need:int, step:int = 1):Boolean
		{
			var k:int = step == 1 && w * h >= 4096 ? blurStep(target, fl, n, w * h) : 1;
			if (k > 1) {
				var less:Array = [];
				for (var i:int = 0; i < n; i++) {
					var f:BitmapFilter = fl[i] as BitmapFilter;
					if (f != null && !f.isNoOp())
						less.push(smallerFilter(f, k));
				}
				var ox:int = ((ux0 % k) + k) % k, oy:int = ((uy0 % k) + k) % k; // (from a whole pixel of the smaller picture on)
				if (renderFilteredGpu(target, m, ct, less, less.length, ux0 - ox, uy0 - oy, Math.ceil((w + ox) / k) + 1, Math.ceil((h + oy) / k) + 1,
						Math.ceil(px / k) + 1, Math.ceil(py / k) + 1, need, k))
					return true;
			}
			if (_smallPieces > 0 && layerFrame >= _smallUntil)
				_smallPieces = 0;
			if (_smallPieces == 0) {
				if (renderInPieces(target, m, ct, fl, n, ux0, uy0, w, h, px, py, need, PIECE_W, step))
					return true;
				// no video memory for three surfaces of that size: smaller ones, for a while (Big Pixel Racing with the 3D
				// picture on: its outlines went to the CPU, 100 to 450 ms a frame; Azahar with 64 MB, 2026-12-22)
				if (need == 0 || (w <= PIECE_SMALL && h <= PIECE_SMALL))
					return false;
				_smallPieces = 1;
				_smallUntil = layerFrame + SMALL_FRAMES;
			}
			return renderInPieces(target, m, ct, fl, n, ux0, uy0, w, h, px, py, need, PIECE_SMALL, step);
		}

		// ADAPTATION: WHAT IS FILTERED ON THE STAGE IS NOT MADE FINER THAN THE SCREEN SHOWS IT. Where the stage is seen at half its size or less, half
		// the width and height has a pixel for each of the screen's, and an object that is only blurred, by 16 pixels and more, has four samples left at a
		// quarter. The GPU fills a layer for each sample and each step: a quarter of the pixels, or a sixteenth. The YuYu's blurs took 88 ms a frame of a New
		// 3DS's GPU [estimated], which Azahar does not show (platform/common/gpu_cost.h; @blur_shown, 2026-12-31). A fine outline (a blur under 3), a bevel and what lies inside stay as they are
		private static function blurStep(target:BitmapData, fl:Array, n:int, area:int):int
		{
			if ((target != layerTarget && _filterStep != 1) || !(GraphicsRaster.shownScale() > 0) || GraphicsRaster.shownScale() > 0.5)
				return 1;
			var step:int = 0;
			for (var i:int = 0; i < n; i++) {
				var f:BitmapFilter = fl[i] as BitmapFilter;
				if (f == null || f.isNoOp())
					continue;
				var blur:BlurFilter = f as BlurFilter, glow:GlowFilter = f as GlowFilter, shadow:DropShadowFilter = f as DropShadowFilter;
				if (blur == null && glow == null && shadow == null && !(f is ColorMatrixFilter))
					return 1;
				// (the object itself is seen as well: a small one keeps its edges, and the blur beside it is made smaller alone, gpu.c filter_soft_run)
				if (blur == null && (area < 49152 || (glow != null && glow.inner) || (shadow != null && shadow.inner)))
					return 1;
				var bx:Number = blur != null ? blur.blurX : glow != null ? glow.blurX : shadow != null ? shadow.blurX : 0;
				var by:Number = blur != null ? blur.blurY : glow != null ? glow.blurY : shadow != null ? shadow.blurY : 0;
				if ((bx > 1 && bx < 3) || (by > 1 && by < 3))
					return 1;
				var most:int = blur != null && bx >= 16 && by >= 16 ? 4 : 2;
				if (step == 0 || most < step)
					step = most;
			}
			return step == 0 ? 1 : step;
		}

		private function renderInPieces(target:BitmapData, m:Matrix, ct:ColorTransform, fl:Array, n:int,
			ux0:int, uy0:int, w:int, h:int, px:int, py:int, need:int, wide:int, step:int = 1):Boolean
		{
			// a high narrow area fits a surface of the same size turned round
			var maxW:int = wide, maxH:int = PIECE_H;
			if (w <= PIECE_H && h > PIECE_H) {
				maxW = PIECE_H;
				maxH = wide;
			}
			if ((w > maxW && maxW < 2 * px + 32) || (h > maxH && maxH < 2 * py + 32))
				return false; // (nothing of a piece would be its own)
			var y:int = 0;
			while (y < h) {
				var top:int = y > py ? y - py : 0;
				var y1:int = top + maxH >= h ? h : top + maxH - py;
				var ph:int = (y1 + py < h ? y1 + py : h) - top;
				var x:int = 0;
				while (x < w) {
					var left:int = x > px ? x - px : 0;
					var x1:int = left + maxW >= w ? w : left + maxW - px;
					var pw:int = (x1 + px < w ? x1 + px : w) - left;
					// (a piece beyond the target shows nothing)
					if (ux0 + x1 * step > 0 && uy0 + y1 * step > 0 && ux0 + x * step < target.width && uy0 + y * step < target.height &&
						!filteredPiece(target, m, ct, fl, n, ux0 + left * step, uy0 + top * step, pw, ph,
							(x - left) * step, (y - top) * step, (x1 - x) * step, (y1 - y) * step, need, step))
						return false;
					x = x1;
				}
				y = y1;
			}
			return true;
		}

		// one piece: the tree and its filters over pw x ph at (x0, y0) of the target; its part (sx, sy, sw, sh) is shown
		private function filteredPiece(target:BitmapData, m:Matrix, ct:ColorTransform, fl:Array, n:int, x0:int, y0:int,
			pw:int, ph:int, sx:int, sy:int, sw:int, sh:int, need:int, step:int):Boolean
		{
			var gbuf:BitmapData = GraphicsRaster.filterLayer(target, pw, ph);
			if (gbuf == null)
				return false;
			var stepOut:int = _filterStep;
			_filterStep = target == layerTarget ? step : stepOut * step; // (a filter inside this one is drawn into this layer)
			var gArea:Rectangle = new Rectangle(0, 0, pw, ph);
			var gOrigin:Point = new Point(0, 0);
			gbuf.fillRect(gArea, 0);
			var savedAlphaG:Number = alpha;
			var savedCtG:Array = _ct;
			alpha = 1;
			_ct = null;
			// the tree is drawn straight into the GPU filter layer: its pictures stay on the GPU (a moving
			// picture is not rasterized again on the CPU every frame through _filterSrcBd, 96 ms at frame 720)
			var local:Matrix = new Matrix(m.a, m.b, m.c, m.d, m.tx - x0, m.ty - y0);
			if (step > 1)
				local.scale(1 / step, 1 / step);
			renderAlone(gbuf, local);
			alpha = savedAlphaG;
			_ct = savedCtG;
			// scratch surfaces only now: nested filtered children have given theirs back (VRAM was short with
			// every level holding its two scratch surfaces while its tree was drawn)
			var gs1:BitmapData = need >= 1 ? GraphicsRaster.filterLayer(target, pw, ph) : null;
			var gs2:BitmapData = need >= 2 && gs1 != null ? GraphicsRaster.filterLayer(target, pw, ph) : null;
			var stepIn:int = _filterStep;
			_filterStep = stepOut;
			if ((need == 0 || (gs1 != null && (need < 2 || gs2 != null))) &&
					GraphicsRaster.filterAttach(gbuf, gs1, gs2)) {
				GraphicsRaster.filterStep(stepIn);
				for (var i:int = 0; i < n; i++) {
					var f:BitmapFilter = fl[i] as BitmapFilter;
					if (f != null && !f.isNoOp())
						f.applyTo(gbuf, gbuf, gArea, gOrigin);
				}
				GraphicsRaster.filterStep(0);
				if (step > 1)
					target.draw(gbuf, new Matrix(step, 0, 0, step, x0, y0), ct, drawBlend(), new Rectangle(x0 + sx, y0 + sy, sw, sh), true);
				else if (sx == 0 && sy == 0 && sw == pw && sh == ph)
					drawFilteredPic(target, gbuf, x0, y0, pw, ph, ct);
				else if (plainCt(ct) && isPlain(drawBlend()))
					target.copyPixels(gbuf, new Rectangle(sx, sy, sw, sh), new Point(x0 + sx, y0 + sy), null, null, true);
				else
					target.draw(gbuf, new Matrix(1, 0, 0, 1, x0, y0), ct, drawBlend(), new Rectangle(x0 + sx, y0 + sy, sw, sh), false);
				GraphicsRaster.filterDone(gbuf);
				return true;
			}
			if (gs1 != null)
				GraphicsRaster.filterFree(gs1);
			if (gs2 != null)
				GraphicsRaster.filterFree(gs2);
			GraphicsRaster.filterFree(gbuf);
			return false;
		}

		private static function plainCt(ct:ColorTransform):Boolean
		{
			return ct == null || (ct.redMultiplier == 1 && ct.greenMultiplier == 1 && ct.blueMultiplier == 1 &&
				ct.alphaMultiplier == 1 && ct.redOffset == 0 && ct.greenOffset == 0 && ct.blueOffset == 0 && ct.alphaOffset == 0);
		}

		private static function isPlain(mode:String):Boolean { return mode == "normal" || mode == "layer" || mode == "shader" || mode == null; }

		private function drawFilteredPic(target:BitmapData, pic:BitmapData, x0:Number, y0:Number, w:int, h:int, ct:ColorTransform):void
		{
			if (plainCt(ct) && isPlain(drawBlend()) && x0 == Math.floor(x0) && y0 == Math.floor(y0)) {
				target.copyPixels(pic, new Rectangle(0, 0, w, h), new Point(x0, y0), null, null, true);
			} else {
				// exact destination coverage: an extra pixel at an integer x0/y0 drew sources larger than
				// w x h (the GPU filter surface is a capacity bucket: pixels beyond the filtered rect held
				// the tree's overflow and made 1 px red/green lines at the right and bottom edges)
				var fx0:int = Math.floor(x0), fy0:int = Math.floor(y0);
				target.draw(pic, new Matrix(1, 0, 0, 1, x0, y0), ct, drawBlend(),
					new Rectangle(fx0, fy0, Math.ceil(x0 + w) - fx0, Math.ceil(y0 + h) - fy0), false);
			}
		}

		// the locally baked filtered picture (renderFiltered): bitmap pixels -> local space -> target, with the
		// object's present matrix and colour transform
		private static function softStep(fl:Array, n:int):int
		{
			// ADAPTATION: a blur followed only by wide glows, shown at half size or less.
			// In an animated stack the leading blur can reach zero before the glows.
			// For a fine symmetric blur, scale only the width beyond the centre sample.
			// This keeps it active as it crosses two pixels during a fade.
			// A zero axis is intentional for a directional blur. A full-size stack needs three
			// large surfaces or 750 ms on the CPU (Waterlollies, Azahar, 2026-12-26).
			var step:int = 0;
			for (var i:int = 0; i < n; i++) {
				var f:BitmapFilter = fl[i] as BitmapFilter;
				if (f == null || f.isNoOp())
					continue;
				if (step == 0 && f is GlowFilter) {
					var firstGlow:GlowFilter = f as GlowFilter;
					// Keep the fractional edge of a symmetric glow as it fades.
					if ((firstGlow.blurX < 3 || firstGlow.blurY < 3) &&
							(firstGlow.blurX != firstGlow.blurY || firstGlow.blurX <= 1))
						return 1;
					step = 2;
				} else if (step == 0) {
					var blur:BlurFilter = f as BlurFilter;
					if (blur == null || ((blur.blurX != blur.blurY || blur.blurX <= 1) &&
							((blur.blurX != 0 && blur.blurX <= 2) || (blur.blurY != 0 && blur.blurY <= 2))) ||
							(blur.blurX == 0 && blur.blurY == 0))
						return 1;
					// A multi-pass blur retains two samples per axis at quarter scale.
					var wide:Number = blur.quality >= 2 ? 8 : 16;
					step = blur.blurX >= wide && blur.blurY >= wide ? 4 : 2;
				} else {
					var glow:GlowFilter = f as GlowFilter;
					// At half resolution three pixels still give the glow a 1.5 pixel kernel.
					// A zero-radius glow can still tint the source. Keep the pass with
					// its original strength instead of promoting the entire stack.
					if (glow == null || ((glow.blurX != 0 || glow.blurY != 0) && (glow.blurX < 3 || glow.blurY < 3)))
						return 1;
					if (glow.blurX < 16 || glow.blurY < 16)
						step = 2;
				}
			}
			return step;
		}

		private static function smallerFilter(f:BitmapFilter, k:int):BitmapFilter
		{
			var blur:BlurFilter = f as BlurFilter;
			if (blur != null) {
				if (blur.blurX == blur.blurY && blur.blurX > 1 && blur.blurX < 3) {
					var narrow:Number = 1 + (blur.blurX - 1) / 4;
					return new BlurFilter(narrow, narrow, blur.quality);
				}
				return new BlurFilter(blur.blurX / k, blur.blurY / k, blur.quality);
			}
			var glow:GlowFilter = f as GlowFilter;
			if (glow != null) {
				var gx:Number = glow.blurX / k, gy:Number = glow.blurY / k;
				if (glow.blurX == glow.blurY && glow.blurX > 1 && glow.blurX < 3)
					gx = gy = 1 + (glow.blurX - 1) / (k * k);
				return new GlowFilter(glow.color, glow.alpha, gx, gy,
					glow.strength, glow.quality, glow.inner, glow.knockout);
			}
			var shadow:DropShadowFilter = f as DropShadowFilter;
			if (shadow != null)
				return new DropShadowFilter(shadow.distance / k, shadow.angle, shadow.color, shadow.alpha, shadow.blurX / k, shadow.blurY / k,
					shadow.strength, shadow.quality, shadow.inner, shadow.knockout, shadow.hideObject);
			return f;
		}

		// The blur of an object that is too large to be filtered at its size (FILTER_MAX_PIXELS), also where only a part of it is in the
		// target: on GPU surfaces while it changes, else in a picture of half or a quarter of its size, drawn back large and smooth, kept
		// while nothing changes. ADAPTATION: a blur hides what the smaller picture has lost; one too fine for that (under 4 of its pixels,
		// at half the size under 3 of the object's: such a stage is shown at about half its size anyway) is not taken (false). A colour matrix looks at one pixel only: beside a blur it is taken in the small picture, alone at full size where
		// there is room for it. Only softStep also takes glows. The YuYu's title was drawn sharp, the Dashkin's scenes bright (T_BigBlur, 2026-12-24)
		private function bigBlur(target:BitmapData, m:Matrix, ct:ColorTransform, fl:Array, n:int,
			ux0:int, uy0:int, ux1:int, uy1:int, px:int, py:int, fKey:Number, soft:int):Boolean
		{
			var least:Number = 1000;
			for (var i:int = 0; i < n; i++) {
				var f:BitmapFilter = fl[i] as BitmapFilter;
				if (f == null || f.isNoOp())
					continue;
				var blur:BlurFilter = f as BlurFilter;
				if (blur == null) {
					if (soft == 1 && !(f is ColorMatrixFilter))
						return false;
					continue;
				}
				if (blur.blurX > 1)
					least = Math.min(least, blur.blurX);
				if (blur.blurY > 1)
					least = Math.min(least, blur.blurY);
			}
			// what the target shows, and as far around it as the blur reaches
			var x0:int = Math.max(ux0, -px), y0:int = Math.max(uy0, -py);
			var w:int = Math.min(ux1, target.width + px) - x0, h:int = Math.min(uy1, target.height + py) - y0;
			if (w <= 0 || h <= 0)
				return true;
			var k:int = 1;
			// (drawn in strips: the object whole, once for all of them, where the smaller picture loses nothing. Each strip blurred its part
			// again with the rows around it, 5 of the 15 seconds in which Happy Wheels builds a level: @blur_strips, 2026-12-25)
			var ww:int = ux1 - ux0, wh:int = uy1 - uy0;
			while (ww * wh > FILTER_MAX_PIXELS * k * k)
				k *= 2;
			var whole:Boolean = _inStrips && least < 1000 && least >= 4 * k;
			if (whole) {
				x0 = ux0;
				y0 = uy0;
				w = ww;
				h = wh;
			} else {
				k = 1;
				while (w * h > FILTER_MAX_PIXELS * k * k)
					k *= 2;
			}
			if (soft > 1) {
				if (k > soft)
					return false;
				k = soft;
			}
			// Restrict the lower threshold to the small stage stack selected above.
			if (k > 1 && least < (k == 2 ? (soft == 2 ? 1 : 3) : soft == 4 ? 8 : 4 * k))
				return false;
			// (from a whole pixel of the smaller picture on: an edge on half a pixel is rounded there, one pixel or more beside its place)
			var offX:int = ((x0 % k) + k) % k, offY:int = ((y0 % k) + k) % k;
			x0 -= offX;
			y0 -= offY;
			w += offX;
			h += offY;
			var wasBad:Boolean = sigBad;
			var wasIgnored:DisplayObject = _ignoreSelfFilter;
			sigBad = false;
			_ignoreSelfFilter = this;
			var key:Number = sigOf(23.9);
			var bad:Boolean = sigBad;
			sigBad = wasBad;
			_ignoreSelfFilter = wasIgnored;
			key = (((key * 0.97 + fKey) * 0.97 + m.a * 7.1 + m.b * 11.3 + m.c * 13.7 + m.d * 17.9) * 0.97);
			if (whole) // (the same for each strip: where the object is in its own picture)
				key = (key * 0.97 + Math.round((m.tx - x0) * 256) * 0.31) * 0.97 + Math.round((m.ty - y0) * 256) * 0.53 + offX * 3.7 + offY * 5.9;
			else
				key = ((key + m.tx * 1.31 + m.ty * 1.73) * 0.97 + x0 * 3.1) * 0.97 + y0 * 5.3;
			key = key * 0.97 + w * 7.1 + h * 11.3;
			// (the kept picture's own scale: what there is room for now is asked only for a new one, @kept_filter)
			if (!bad && _filterLocBd != null && _filterLocKey == key)
				k = Math.round(1 / _filterLocScale);
			else {
				// (standing still for FILTER_STILL frames, one object a frame, as in renderFiltered: a cartoon is drawn anew in every
				// second frame, and the picture kept after one equal frame was made on the CPU each time, 218 ms: littleFoot, 2026-12-25)
				if (bad || _filterNowKey != key) {
					_filterNowKey = key;
					_filterNowSince = layerFrame;
				}
				var need:int = gpuFilterNeed(target, fl, n);
				var stageBlur:Boolean = need >= 0 && soft == 1 && !whole && n == 1 && least < 1000 && k > 1 &&
					w * h >= 65536 * k * k && onStage(target) && GraphicsRaster.shownScale() > 0 && GraphicsRaster.shownScale() <= 0.5;
				// Keep the scale of the cached path for large backdrops. Share overlap between
				// neighbouring pieces, with one extra tap for bilinear sampling.
				if (stageBlur && k == 2) {
					// ADAPTATION: fit a broad backdrop in one surface when at least four
					// blur samples remain. A second pass over the same tree missed the frame budget.
					var stride:int = least >= 12 && GraphicsRaster.shownScale() <= 0.42 &&
						w < 3 * PIECE_SMALL && h < 3 * PIECE_SMALL && (w > 2 * PIECE_SMALL || h > 2 * PIECE_SMALL) ? 3 : k;
					var reduced:Array = [smallerFilter(fl[0] as BitmapFilter, stride)];
					if (renderFilteredGpu(target, m, ct, reduced, 1, x0, y0, Math.ceil(w / stride), Math.ceil(h / stride),
							Math.ceil(px / stride) + 1, Math.ceil(py / stride) + 1, need, stride))
						return true;
				}
				// On a stage seen at half its size or less the GPU goes on with it when it stands still: it fills few pixels, and to make the kept
				// picture (and all filtered things in it) on the processor was a frame of 100 to 190 ms at the start of each scene (@blur_nested)
				var stays:Boolean = need >= 0 && !whole && onStage(target) && GraphicsRaster.shownScale() > 0 && GraphicsRaster.shownScale() <= 0.5;
				if (!stays && layerFrame - _filterNowSince >= FILTER_STILL && _filterMade != layerFrame) {
					_filterMade = layerFrame;
				} else {
					var tx0:int = Math.max(x0, 0), ty0:int = Math.max(y0, 0);
					if (soft == 1 && need >= 0 && renderFilteredGpu(target, m, ct, fl, n, tx0, ty0, Math.min(x0 + w, target.width) - tx0,
							Math.min(y0 + h, target.height) - ty0, px, py, need))
						return true;
				}
				// (asked only here, when the picture is made: the question takes the block, @colour_large)
				if (soft == 1 && least == 1000 && w * h <= FILTER_WHOLE_MAX_PIXELS && NativePicture.roomFor(w, h))
					k = 1;
				var sw:int = Math.ceil(w / k), sh:int = Math.ceil(h / k);
				if (soft > 1 && sw < PIECE_SMALL && sh < PIECE_SMALL) {
					var scratch:int = gpuFilterNeed(target, fl, n);
					if (scratch >= 0) {
						var small:Array = [];
						for (i = 0; i < n; i++) {
							f = fl[i] as BitmapFilter;
							if (f != null && !f.isNoOp())
								small.push(smallerFilter(f, k));
						}
						// One extra cleared texel for smoothing. If VRAM is full use the same scale below.
						if (filteredPiece(target, m, ct, small, small.length, x0, y0, sw + 1, sh + 1, 0, 0, w, h, scratch, k))
							return true;
						// ADAPTATION: with only 128-square surfaces left, keep a soft
						// stack on the GPU if a third-scale copy still fits. The
						// original half-size CPU path remains the last resort.
						if (k == 2 && (sw >= 128 || sh >= 128) && w <= 381 && h <= 381 &&
								GraphicsRaster.shownScale() <= 0.42) {
							var third:Array = [];
							for (i = 0; i < n; i++) {
								f = fl[i] as BitmapFilter;
								if (f != null && !f.isNoOp())
									third.push(smallerFilter(f, 3));
							}
							if (filteredPiece(target, m, ct, third, third.length, x0, y0, Math.ceil(w / 3) + 1,
									Math.ceil(h / 3) + 1, 0, 0, w, h, scratch, 3))
								return true;
						}
					}
				}
				if (_filterLocBd == null || _filterLocBd.width != sw || _filterLocBd.height != sh)
					_filterLocBd = new BitmapData(sw, sh, true, 0);
				var all:Rectangle = new Rectangle(0, 0, sw, sh);
				_filterLocBd.fillRect(all, 0);
				var wasAlpha:Number = alpha, wasCt:Array = _ct;
				alpha = 1;
				_ct = null;
				NativePicture.keepBegin();
				renderAlone(_filterLocBd, new Matrix(m.a / k, m.b / k, m.c / k, m.d / k, (m.tx - x0) / k, (m.ty - y0) / k));
				alpha = wasAlpha;
				_ct = wasCt;
				for (i = 0; i < n; i++) {
					f = fl[i] as BitmapFilter;
					if (f == null || f.isNoOp())
						continue;
					f = smallerFilter(f, k);
					f.applyTo(_filterLocBd, _filterLocBd, all, new Point(0, 0));
				}
				NativePicture.keepEnd(2, sw * sh, n);
				_filterLocKey = bad ? NaN : key;
				_filterLocScale = 1 / k;
			}
			target.draw(_filterLocBd, new Matrix(k, 0, 0, k, x0, y0), ct, drawBlend(), null, true);
			return true;
		}

		// an object that is too large to be filtered, and what its filter adds: below it, on it, or alone where the filter leaves the
		// object out (knockout: the hill of littleFoot's night was black in front of all, 2026-12-25)
		private function renderWithShadow(target:BitmapData, m:Matrix, ct:ColorTransform, fl:Array, n:int, live:int, fKey:Number):void
		{
			var f:BitmapFilter = null;
			for (var i:int = 0; i < n; i++) {
				var one:BitmapFilter = fl[i] as BitmapFilter;
				if (one != null && !one.isNoOp())
					f = one;
			}
			var at:int = live == 1 ? f.aloneAt() : BitmapFilter.BELOW;
			if (at != BitmapFilter.ABOVE)
				bigShadow(target, m, ct, f, live, fKey, at);
			if (at != BitmapFilter.INSTEAD)
				renderTree(target, m, ct);
			if (at == BitmapFilter.ABOVE)
				bigShadow(target, m, ct, f, live, fKey, at);
		}

		// What the filter of an object that is too large to be filtered (FILTER_MAX_PIXELS) adds, a shadow, a glow, a bevel: that
		// alone, made once in a small picture when the object is the same for a second time (at once where nothing else is seen of the
		// object), and drawn at its size. The object itself stays sharp. Lume's key ring and wires fill the stage and had no
		// shadow at all (2026-12-22; T_BigShadow). ADAPTATION: a changing object has none while it changes, and only one filter is taken
		private function bigShadow(target:BitmapData, m:Matrix, ct:ColorTransform, f:BitmapFilter, live:int, fKey:Number, at:int):void
		{
			var scale:Number = Math.sqrt(Math.abs(m.a * m.d - m.b * m.c)) / _rootScale;
			if (live != 1 || f.shadowAlone(1) == null || !(scale > 0) || !boundsMeasure(0, 1, 0, 0, 1, 0, 0))
				return;
			var l:int = Math.floor(measL), t:int = Math.floor(measT);
			var lw:int = Math.ceil(measR) - l, lh:int = Math.ceil(measB) - t;
			if (lw <= 0 || lh <= 0)
				return;
			var wasFlat:Boolean = _flatSelf, wasBad:Boolean = sigBad;
			var wasIgnored:DisplayObject = _ignoreSelfFilter;
			sigBad = false;
			_flatSelf = true;
			_ignoreSelfFilter = this;
			var key:Number = sigOf(19.1);
			var bad:Boolean = sigBad;
			sigBad = wasBad;
			_flatSelf = wasFlat;
			_ignoreSelfFilter = wasIgnored;
			if (bad && at != BitmapFilter.INSTEAD)
				return;
			var alone:Number = ((key * 0.97 + l * 3.1) * 0.97 + t * 5.3) * 0.97 + lw * 7.1 + lh * 11.3; // (the object without its filter)
			key = (((key * 0.97 + fKey) * 0.97 + l * 3.1) * 0.97 + t * 5.3) * 0.97 + lw * 7.1 + lh * 11.3;
			// r: the small picture's pixels for one of the stage's
			var r:Number = Math.min(1, Math.sqrt(SHADOW_MAX_PIXELS / (lw * scale * lh * scale)));
			var s:Number = scale * r;
			if (bad || _filterLocBd == null || _filterLocKey != key || s < _filterLocScale * 0.8 || s > _filterLocScale * 1.25) {
				if (_filterLocSeen != key && !_inStrips && at != BitmapFilter.INSTEAD) { // (strips: drawn into a picture once, and the next strip has it as well)
					_filterLocSeen = key;
					_filterLocBd = null;
					return;
				}
				var small:BitmapFilter = f.shadowAlone(r);
				var px:int = small.padX(), py:int = small.padY();
				var w:int = Math.ceil(lw * s) + 2 * px, h:int = Math.ceil(lh * s) + 2 * py;
				NativePicture.keepBegin();
				var pic:BitmapData = new BitmapData(w, h, true, 0);
				var wasAlpha:Number = alpha, wasCt:Array = _ct;
				alpha = 1;
				_ct = null;
				// the same object for a second time, only its filter has changed (a glow that grows): the object is drawn into a
				// picture of its own, with some room for a wider filter, and each filter runs on a copy (@shadow_source)
				alone = alone * 0.97 + s * 19.7;
				var again:Boolean = !bad && _filterSrcKey == alone;
				if (!again) {
					_filterSrcKey = bad ? NaN : alone;
					_filterSrcBd = null;
				} else if (_filterSrcBd == null && NativePicture.roomFor(w + 16, h + 16)) {
					_filterSrcBd = new BitmapData(w + 16, h + 16, true, 0);
					renderAlone(_filterSrcBd, new Matrix(s, 0, 0, s, px + 8 - l * s, py + 8 - t * s));
				}
				if (again && _filterSrcBd != null)
					pic.copyPixels(_filterSrcBd, new Rectangle(0, 0, _filterSrcBd.width, _filterSrcBd.height),
						new Point((w - _filterSrcBd.width) >> 1, (h - _filterSrcBd.height) >> 1));
				else
					renderAlone(pic, new Matrix(s, 0, 0, s, px - l * s, py - t * s));
				alpha = wasAlpha;
				_ct = wasCt;
				small.applyTo(pic, pic, new Rectangle(0, 0, w, h), new Point(0, 0));
				NativePicture.keepEnd(3, w * h, again ? 1 : 2);
				_filterLocBd = pic;
				_filterLocKey = key;
				_filterLocScale = s;
				_filterLocBl = l;
				_filterLocBt = t;
				_filterLocPx = px;
				_filterLocPy = py;
				_filterLocW = w;
				_filterLocH = h;
			}
			drawFilteredLocal(target, m, ct);
		}

		private function drawFilteredLocal(target:BitmapData, m:Matrix, ct:ColorTransform):void
		{
			var inv:Number = 1 / _filterLocScale;
			var ox:Number = _filterLocBl - _filterLocPx * inv;
			var oy:Number = _filterLocBt - _filterLocPy * inv;
			var dm:Matrix = new Matrix(m.a * inv, m.b * inv, m.c * inv, m.d * inv,
				m.a * ox + m.c * oy + m.tx, m.b * ox + m.d * oy + m.ty);
			target.draw(_filterLocBd, dm, ct, drawBlend(), null, true);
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
			throughRect(x, y, x + w, y + h, m[0], m[1], m[2], m[3], m[4], m[5]);
			return [measL, measT, measR, measB];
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
			_filterStep = 0;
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
		internal static var layerFrame:int = 0;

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
		// the triangles a shape may be instead of a layer: one too large to be kept (its pixels would be made and uploaded at every
		// draw), and a small one whose kept picture was made anew in the frame before as well (it turns, grows or moves by parts of a pixel)
		private static const POLYGONS_LARGE:int = 1500;
		private static const POLYGONS_SMALL:int = 96;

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

		// has the GPU drawn all of renderContent already, into target (Shape, Sprite: their Graphics.trianglesOn)?
		public function contentDrawn(target:BitmapData, m:Matrix, ct:ColorTransform):Boolean
		{
			return false;
		}

		// the same for any shape, as at most `most` triangles (Shape, Sprite: their Graphics.polygonsOn)
		public function contentPolygons(target:BitmapData, m:Matrix, ct:ColorTransform, most:int):Boolean
		{
			return false;
		}

		// renderContent, through a layer when the target is the recorded stage picture
		public function drawContent(target:BitmapData, m:Matrix, ct:ColorTransform):void
		{
			// a layer for the stage picture, and for a bitmap whose drawing is recorded for the GPU (a
			// camera buffer that became a GPU surface: Flixel's FlxPath.drawDebug draws FlxG.flashGfxSprite
			// into Camera.buffer; written straight into its pixels, the path never showed)
			// one with a blend mode is a picture first, everywhere (T_FilterBlend, 2026-12-24)
			var mode:String = asMask ? null : drawBlend();
			var blended:Boolean = !isPlain(mode);
			var straight:Boolean = target != layerTarget && !NativePicture.recorded(target);
			if (!pixelContent() || (straight && !blended)) {
				renderContent(target, m, ct);
				return;
			}
			// filled rectangles of one colour or of a gradient along one axis: GPU commands straight into the
			// target, no layer rasterized and uploaded (Kingdom's Sky and Haze, a new Shape every time: a new
			// 288x160 cache layer twice a frame while the weather changed, 2026-11-27)
			if (!blended && contentDrawn(target, m, ct))
				return;
			if (!blended && contentRecordable(target, m, ct)) {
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
			if (!blended && w * h > CACHE_MAX_PIXELS && contentPolygons(target, m, ct, POLYGONS_LARGE))
				return;
			if (key != -1 && w * h <= CACHE_MAX_PIXELS && noOff) {
				keepsLayers();
				var same:Boolean = _cacheBd != null && _cacheKey == key && _cacheBd.width == w && _cacheBd.height == h &&
					_cacheHasM && _cacheMa == m.a && _cacheMb == m.b && _cacheMc == m.c &&
					_cacheMd == m.d && _cacheMtx == tx && _cacheMty == ty;
				// drawn again with other content in the same frame: a recorded command still reads the
				// cache's pixels, so this one takes a layer
				if (blended && !straight && !same && _cacheHasM && layerFrame - _cacheFrame <= 1) {
					_cacheFrame = layerFrame;
					groupPieces(target, m, ct, x0, y0, x1, y1, mode, false, true);
					return;
				}
				if (!blended && !same && _cacheHasM && layerFrame - _cacheFrame <= 1 && contentPolygons(target, m, ct, POLYGONS_SMALL)) {
					_cacheFrame = layerFrame; // (still changing)
					return;
				}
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
					if (plain && !blended && !(layerSmooth && target == layerTarget)) {
						_scratchRect.x = 0; _scratchRect.y = 0; _scratchRect.width = w; _scratchRect.height = h;
						_scratchPt.x = x0; _scratchPt.y = y0;
						target.copyPixels(_cacheBd, _scratchRect, _scratchPt, null, null, true);
					} else {
						_scratchMx.a = 1; _scratchMx.b = 0; _scratchMx.c = 0; _scratchMx.d = 1; _scratchMx.tx = x0; _scratchMx.ty = y0;
						target.draw(_cacheBd, _scratchMx, plain ? null : ct, blended ? mode : null, null, layerSmooth && target == layerTarget);
					}
					return;
				}
			}
			// (the smoke over Happy Wheels' menu, 900x500 that move in every frame: 412 ms on the CPU. Azahar, 2026-12-24)
			if (blended && !straight) {
				groupPieces(target, m, ct, x0, y0, x1, y1, mode, false, true);
				return;
			}
			_scratchLmMx.a = m.a; _scratchLmMx.b = m.b; _scratchLmMx.c = m.c;
			_scratchLmMx.d = m.d; _scratchLmMx.tx = tx; _scratchLmMx.ty = ty;
			var layer:BitmapData = straight ? cutLayer(w, h) : layerOf(w, h);
			_scratchRect.x = 0; _scratchRect.y = 0; _scratchRect.width = w; _scratchRect.height = h;
			layer.fillRect(_scratchRect, 0);
			renderContent(layer, _scratchLmMx, ct);
			_scratchRect.x = 0; _scratchRect.y = 0; _scratchRect.width = w; _scratchRect.height = h;
			_scratchPt.x = x0; _scratchPt.y = y0;
			if (blended || (layerSmooth && target == layerTarget)) {
				_scratchMx.a = 1; _scratchMx.b = 0; _scratchMx.c = 0; _scratchMx.d = 1; _scratchMx.tx = x0; _scratchMx.ty = y0;
				_scratchRect.x = x0; _scratchRect.y = y0; // (the layer may be larger: only its w x h part)
				target.draw(layer, _scratchMx, null, blended ? mode : null, _scratchRect, layerSmooth && target == layerTarget);
			} else {
				target.copyPixels(layer, _scratchRect, _scratchPt, null, null, true);
			}
			if (straight)
				_cuts--;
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
		public static function largestCut():int // (a test looks at it: T_MaskPieces)
		{
			var most:int = 0;
			for (var i:int = 0; i < _cutPool.length; i++)
				most = Math.max(most, _cutPool[i].width * _cutPool[i].height);
			return most;
		}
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
			if (t == null)
				throw new TypeError("Error #2007: Parameter transform must be non-null.", 2007);
			var m:flash.geom.Matrix = t.matrix;
			var c:flash.geom.ColorTransform = t.colorTransform;
			var tr:Transform = new Transform(this);
			tr.matrix = m;
			tr.colorTransform = c;
		}

		public static const IDENTITY_CT:Array = [1, 1, 1, 1, 0, 0, 0, 0];

		// BitmapData.draw(this, matrix, colorTransform): the object's content and children through
		// matrix; its own x, y, scale, rotation, alpha and visible are not used, its filters are (Flash)
		public function drawOnto(target:BitmapData, hasMatrix:Boolean, matrix:Matrix, hasColorTransform:Boolean, colorTransform:ColorTransform,
			blendMode:String = null, clipRect:Rectangle = null, smoothing:Boolean = false):void
		{
			var m:Matrix = (hasMatrix && matrix != null) ? matrix : IDENTITY_MX;
			var ct:ColorTransform = (hasColorTransform && colorTransform != null) ? colorTransform : null;
			if ((blendMode == null || blendMode == "normal") && clipRect == null) {
				var small:BitmapData = GraphicsRaster.smallOf(target);
				if (small != null) {
					// (a filter's reach is as wide as in the whole picture: twice as wide for what is seen)
					var sx:Number = small.width / target.width, sy:Number = small.height / target.height;
					drawOnto(small, true, new Matrix(m.a * sx, m.b * sy, m.c * sx, m.d * sy, m.tx * sx, m.ty * sy), hasColorTransform, colorTransform,
						blendMode, clipRect, smoothing);
					GraphicsRaster.smallDrawn(target);
					return;
				}
				if (!(GraphicsRaster.sheets(target) && drawOntoPart(target, m, ct)))
					renderDrawn(target, m, ct);
				return;
			}
			// a blend mode or a clip (they were dropped: audit GFX-03, 2026-11-25): the object drawn into a
			// clear layer of the target's size, the layer drawn onto the target with them
			var layer:BitmapData = new BitmapData(target.width, target.height, true, 0);
			renderDrawn(layer, m, ct);
			target.draw(layer, null, null, blendMode, clipRect, smoothing);
			layer.dispose();
		}

		// the scrollRect of the object that is drawn cuts it as well: it is part of what the object shows, not of where it is (it was
		// dropped and all of the object drawn, 2026-12-24; Flash Player 32 cuts and moves it).
		// ADAPTATION: not with filters of its own (they are drawn, uncut, as before) nor with a mask
		private function drawnClipped():Boolean
		{
			return scrollRect != null && _mask == null && ownFilters.length == 0;
		}

		private function renderDrawn(target:BitmapData, m:Matrix, ct:ColorTransform):void
		{
			if (drawnClipped())
				renderClipped(target, m, ct);
			else
				renderFiltered(target, m, ct);
		}

		// into a large picture that has no pixels (flash/bitmap_sheet.h): only the part under the object is made. The bounds have no
		// filters in them: what this object's and those inside it reach further is added (false: draw it whole)
		private function drawOntoPart(target:BitmapData, m:Matrix, ct:ColorTransform):Boolean
		{
			if (drawnClipped())
				throughRect(0, 0, scrollRect.width, scrollRect.height, m.a, m.b, m.c, m.d, m.tx, m.ty);
			else if (!boundsMeasure(0, m.a, m.b, m.c, m.d, m.tx, m.ty))
				return false;
			_reachX = _reachY = 2;
			filterReach(2, 2);
			var l:Number = measL - _reachX, t:Number = measT - _reachY, r:Number = measR + _reachX, b:Number = measB + _reachY;
			var part:BitmapData = GraphicsRaster.sheetPart(target, l, t, r, b);
			if (part == null)
				return drawOntoStrips(target, m, ct, l, t, r, b);
			var x:int = GraphicsRaster.sheetX(), y:int = GraphicsRaster.sheetY();
			renderDrawn(part, new Matrix(m.a, m.b, m.c, m.d, m.tx - x, m.ty - y), ct);
			return GraphicsRaster.sheetBack(target, part, x, y);
		}

		// how far the filters from here down reach, in _reachX and _reachY; x, y: those of the objects above. (A child's were left out:
		// its shadow ended with the object, T_BigShadow, 2026-12-24)
		private static var _reachX:int, _reachY:int;
		public function filterReach(x:int, y:int):void
		{
			x += reachOwn(true);
			y += reachOwn(false);
			if (x > _reachX)
				_reachX = x;
			if (y > _reachY)
				_reachY = y;
		}

		protected function reachOwn(across:Boolean):int
		{
			var fl:Array = ownFilters, reach:int = 0;
			for (var i:int = 0; fl != null && i < fl.length; i++) {
				var f:BitmapFilter = fl[i] as BitmapFilter;
				if (f != null && !f.isNoOp())
					reach += across ? f.padX() : f.padY();
			}
			return reach;
		}

		// an object over most of such a picture: strips of it, one after another. Filtered only where renderFiltered would not
		// filter it either (too large): a strip alone does not have what a filter reads above and below it
		private function drawOntoStrips(target:BitmapData, m:Matrix, ct:ColorTransform, l:Number, t:Number, r:Number, b:Number):Boolean
		{
			l = Math.max(0, l);
			t = Math.max(0, t);
			r = Math.min(target.width, r);
			b = Math.min(target.height, b);
			if (!(r > l) || !(b > t))
				return true;
			var fl:Array = ownFilters;
			for (var i:int = 0; fl != null && i < fl.length; i++) {
				var f:BitmapFilter = fl[i] as BitmapFilter;
				if (f != null && !f.isNoOp() && ((r - l) * (b - t) <= FILTER_MAX_PIXELS || fl.length > 1 || f.shadowAlone(1) != null))
					return false;
			}
			// (sheetPart takes no more than a quarter of the picture: with 131072 pixels a strip, one of 800x600 got none)
			var high:int = Math.max(32, Math.floor(Math.min(STRIP_PIXELS, target.width * target.height / 4) / (r - l + 32) / 32) * 32);
			var done:Boolean = false, was:Boolean = _inStrips;
			for (var y:int = Math.floor(t / 32) * 32; y < b; y += high) {
				var part:BitmapData = GraphicsRaster.sheetPart(target, l, y, r, Math.min(b, y + high));
				if (part == null)
					return done; // (the first one: not such a picture)
				var x0:int = GraphicsRaster.sheetX(), y0:int = GraphicsRaster.sheetY();
				_inStrips = true;
				if (drawnClipped())
					renderClipped(part, new Matrix(m.a, m.b, m.c, m.d, m.tx - x0, m.ty - y0), ct);
				else
					renderTree(part, new Matrix(m.a, m.b, m.c, m.d, m.tx - x0, m.ty - y0), ct);
				_inStrips = was;
				if (!GraphicsRaster.sheetStrip(target, part, x0, y0))
					return done;
				part.dispose();
				done = true;
			}
			return true;
		}
		private static const STRIP_PIXELS:int = 131072; // 512 KB
		private static var _inStrips:Boolean = false; // drawOntoStrips draws now

		// BitmapData.draw(source, ...) with a source whose type the program does not give (clip.background of a MovieClip):
		// a display object or a bitmap, seen when it runs (as2c emit.py draw_display)
		public static function drawSource(target:BitmapData, source:*, hasMatrix:Boolean, matrix:Matrix, hasColorTransform:Boolean,
			colorTransform:ColorTransform, blendMode:String = null, clipRect:Rectangle = null, smoothing:Boolean = false):void
		{
			if (source is DisplayObject) {
				(source as DisplayObject).drawOnto(target, hasMatrix, matrix, hasColorTransform, colorTransform, blendMode, clipRect, smoothing);
				return;
			}
			target.draw(source as BitmapData, hasMatrix ? matrix : null, hasColorTransform ? colorTransform : null, blendMode, clipRect,
				smoothing);
		}

		public function hitTestObject(obj:DisplayObject):Boolean
		{
			if (obj == null)
				throw new TypeError("Error #2007: Parameter obj must be non-null.", 2007);
			var a:HitBox = hitBox(), b:HitBox = obj.hitBox();
			return a.any && b.any && a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
		}

		// the bounds on the stage, measured once for all hitTestObject calls until something of the display tree is written. A
		// game that tests every body against every other measured each of them, with all its children, some fifty times a frame
		// (Alter: 120 ms of a 3DS frame, tools/azahar/azahar_profile.py, 2026-12-23)
		private var _hitBox:HitBox;
		private function hitBox():HitBox
		{
			var h:HitBox = _hitBox;
			if (h != null && boxHolds(h.stamp))
				return h;
			if (h == null) {
				h = new HitBox();
				_hitBox = h;
			}
			concatenatedNow();
			h.any = boundsMeasure(0, cA, cB, cC, cD, cX, cY);
			h.left = measL;
			h.top = measT;
			h.right = measR;
			h.bottom = measB;
			h.stamp = shownLook();
			return h;
		}

		// What was written since the last look (GraphicsRaster.displayStamp): the object gets the number, and all above it get it as
		// "inside". Each write is looked at once, not once for every box: Alter's 60 bodies are asked for thousands of times a frame,
		// and a box was given up after 64 writes, 290 measured again a frame (2026-12-23)
		private static var _shownSeen:uint = 1; // (as3_displayStamp and as3_shownRead begin with it: no entry is there yet)
		private static var _shownAll:uint = 0; // anything may have changed then
		private var _movedAt:uint = 0;
		private var _insideAt:uint = 0;
		// what this object is a part of: its parent, or the button whose state it is (SimpleButton.addBounds)
		internal var holder:DisplayObject;
		private function over():DisplayObject
		{
			return _parent != null ? _parent : holder;
		}

		// does what was measured of the content at `stamp` hold (contents alone: the object itself may have moved)
		protected function insideHolds(stamp:uint):Boolean
		{
			shownLook();
			return int(stamp - _shownAll) >= 0 && int(stamp - _insideAt) >= 0;
		}

		// was nothing written since that could have changed anything (a picture disposed of, more writes than are remembered)
		protected static function allSeen(stamp:uint):Boolean
		{
			return int(stamp - _shownAll) >= 0;
		}

		// has this object, or something in it, changed since: for its container (DisplayObjectContainer.findStill), after shownLook
		internal var lively:Boolean = false;
		internal function changedSince(stamp:uint):Boolean
		{
			return int(stamp - _movedAt) < 0 || int(stamp - _insideAt) < 0;
		}

		protected static function shownNow():uint
		{
			return _shownSeen;
		}

		private static function shownLook():uint
		{
			var now:uint = GraphicsRaster.displayStamp();
			if (now == _shownSeen)
				return now;
			if (now - _shownSeen >= GraphicsRaster.shownKept()) {
				_shownAll = _shownSeen = now;
				return now;
			}
			for (var at:uint = _shownSeen + 1; at != now + 1; at++) {
				var o:Object = GraphicsRaster.shownAt(at);
				var kind:int = GraphicsRaster.shownKind(at);
				if (kind == 0) {
					_shownAll = now;
					break;
				}
				if (kind == 3)
					continue; // (what it was in was written when it left)
				var c:DisplayObject = o as DisplayObject;
				if (c == null) {
					if (!(o is Graphics) || (o as Graphics).holder == null)
						continue; // (never measured)
					c = (o as Graphics).holder;
				} else if (kind == 1) {
					if (c._movedAt == now)
						continue;
					c._movedAt = now;
					c = c.over();
				}
				for (; c != null && c._insideAt != now; c = c.over())
					c._insideAt = now;
			}
			_shownSeen = now;
			return now;
		}

		// A Bitmap can change source without changing dimensions, smoothing or
		// pixel generation. A cached ancestor cannot infer that from sigOf().
		// Walk the same parent / button-state chain as the bounds tracker.
		internal function bitmapSourceChanged():void
		{
			for (var p:DisplayObject = this; p != null; p = p.over()) {
				if (p._keeps)
					p.forgetBitmapLayers();
				// A sibling used as a mask also contributes to its owner's layer.
				if (p._maskOwner != null && p._maskOwner._keeps)
					p._maskOwner.forgetBitmapLayers();
			}
		}

		private function forgetBitmapLayers():void
		{
			if (_keptFrame == layerFrame) {
				// Commands already recorded can still read these pictures.
				dropLayers();
			} else {
				// Reuse the storage, never the previous pixels.
				_clipMade = NaN;
				_filterKey = NaN;
				_filterSrcKey = NaN;
				_filterLocKey = NaN;
			}
			_filterLocSeen = NaN;
			_filterNowKey = NaN;
		}

		// was nothing written since `stamp` that can move this object's bounds: only numbers of objects that are neither above nor
		// inside it, or contents of others? (the numbers go round: differences)
		private function boxHolds(stamp:uint):Boolean
		{
			shownLook();
			if (int(stamp - _shownAll) < 0 || int(stamp - _insideAt) < 0)
				return false;
			for (var p:DisplayObject = this; p != null; p = p._parent) {
				if (int(stamp - p._movedAt) < 0)
					return false;
			}
			return true;
		}
	}
}
