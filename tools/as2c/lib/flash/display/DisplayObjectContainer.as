// flash.display.DisplayObjectContainer written in AS3 (tools/as2c/lib). Rules from the Flash Player
// documentation:
// * a child added somewhere else is first removed from its old parent; added to its own parent it
//   moves to the given index;
// * adding: Event.ADDED (bubbles) from the child, then Event.ADDED_TO_STAGE (does not bubble) to
//   the child and each of its descendants when the container is on the stage;
// * removing: Event.REMOVED (bubbles), then REMOVED_FROM_STAGE to the child and its descendants,
//   both while the child is still in the list;
// * errors: #2006 index out of bounds (RangeError), #2024 a child of itself, #2150 a child of one
//   of its children, #2025 not a child of the caller (ArgumentError).
package flash.display
{
	import flash.display.BitmapData;
	import flash.events.Event;
	import flash.events.EventDispatcher;
	import flash.geom.ColorTransform;
	import flash.geom.Matrix;
	import flash.geom.Point;
	import flash.geom.Rectangle;
	import flash.text.TextSnapshot;

	public class DisplayObjectContainer extends InteractiveObject
	{
		public var mouseChildren:Boolean = true;
		public var tabChildren:Boolean = true;
		private var _children:Array = [];

		public function DisplayObjectContainer()
		{
			super();
		}

		// the static texts among its children
		public function get textSnapshot():TextSnapshot
		{
			return TextSnapshot.of(this);
		}

		public function get numChildren():int
		{
			return _children.length;
		}

		// with shapeFlag the shapes of the content, not the box around all of it (a hole between two children is
		// no hit): each child's own test, then the container's own drawing. A mask is no hit, and a masked child only inside it:
		// Super Mario 63's hero swam in the air, in the part of the cave water's pattern that its mask cuts away (2026-12-22)
		override public function hitTestLocal(lx:Number, ly:Number):Boolean
		{
			for (var i:int = 0; i < _children.length; i++) {
				var c:DisplayObject = _children[i] as DisplayObject;
				if (!c.isMaskObject() && c.hitTestFromParent(lx, ly) && c.maskHitFromParent(lx, ly))
					return true;
			}
			return contentHitTest(lx, ly);
		}

		// The object a mouse event at stage point (x, y) goes to (the platform asks the Stage): the
		// top-most visible object there, from the last child down; a picture without mouse events of its
		// own (Bitmap, Shape) gives its container; mouseChildren = false makes the container the target.
		// What takes no mouse (mouseEnabled = false) lets an object under it be picked; only when there is
		// none the parent takes it (Ruffle: mouse_pick_avm2). Between the children there is no hit on the
		// container. null: nothing here (the Stage).
		private var passedUp:Boolean; // the last search found only what takes no mouse

		// (object) -> may the mouse go to it; null: to any (AS3). In an AS2 movie only a button, a clip with a mouse handler
		// and an input text take it, and what is behind anything else gets it (avm1.c Avm1Movie_ownMouse; @avm1_extra)
		public static var takesMouse:Function = null;

		// (object) -> the object whose shape takes the mouse for it, or null: the hitArea of an AS2 movie's clip (avm1.c)
		public static var areaOf:Function = null;

		// ... or something in it (EventDispatcher.nativeHears)
		override public function nativeHears(own:Array = null):String
		{
			var what:String = super.nativeHears(own);
			for (var i:int = 0; what == null && i < _children.length; i++) {
				var c:DisplayObject = _children[i] as DisplayObject;
				if (c.visible)
					what = c.nativeHears();
			}
			return what;
		}

		// Sprite.hitArea
		internal function mouseArea():DisplayObject
		{
			return areaOf == null ? null : areaOf(this) as DisplayObject;
		}

		public function mouseTargetAt(x:Number, y:Number):InteractiveObject
		{
			// with a hit area its shape, seen or not, stands for the object's own drawing and pictures (T_HitArea). The interactive
			// children keep their own mouse; in an AS2 movie what is inside a clip that acts as a button gets none
			var area:DisplayObject = mouseArea();
			if (area != null) {
				if (mouseChildren && takesMouse == null) {
					for (var k:int = _children.length - 1; k >= 0; k--) {
						var inside:InteractiveObject = _children[k] is InteractiveObject ? pickChild(_children[k], x, y) : null;
						if (inside != null)
							return inside;
					}
				}
				passedUp = area.hitShapeAt(x, y);
				return passedUp && mouseEnabled ? this : null;
			}
			// ActionScript 3 asks the interactive children first and the shapes and bitmaps after them, whatever their depths
			// (Ruffle's mouse_pick_avm2): a picture that lies over a button does not take its click (Burrito Bison's menu). In
			// ActionScript 1 (takesMouse) the depths alone count
			var interactiveFirst:Boolean = takesMouse == null;
			var later:Boolean = false;
			var hit:InteractiveObject;
			var i:int;
			passedUp = false;
			for (i = _children.length - 1; i >= 0; i--) {
				if (interactiveFirst && !(_children[i] is InteractiveObject)) {
					later = true;
					continue;
				}
				hit = pickChild(_children[i], x, y);
				if (hit != null)
					return hit;
			}
			for (i = _children.length - 1; later && i >= 0; i--) {
				if (_children[i] is InteractiveObject)
					continue;
				hit = pickChild(_children[i], x, y);
				if (hit != null)
					return hit;
			}
			// the container's own drawing (a Sprite's graphics)
			var own:Array = contentRect();
			if (own != null) {
				var b:Array = rectThrough(own[0], own[1], own[2] - own[0], own[3] - own[1], concatenatedMatrix());
				if (b != null && x >= b[0] && x < b[2] && y >= b[1] && y < b[3])
					passedUp = true;
			}
			if (passedUp && mouseEnabled && (takesMouse == null || takesMouse(this)))
				return this;
			return null;
		}

		// one child of mouseTargetAt: what it gives the mouse to, or null; passedUp: something is there that takes no mouse
		private function pickChild(c:DisplayObject, x:Number, y:Number):InteractiveObject
		{
			if (!c.visible)
				return null;
			// as it is drawn (renderClipped): a mask object is not drawn, an object shows only inside
			// its scrollRect and where its mask is (the mask's bounds); the stylus went to what was
			// cut away and to the masks themselves (audit EKT-07, 2026-11-25)
			if (c.isMaskObject())
				return null;
			// the point the object's own drawing and its children are tested at: with a scrollRect they are
			// drawn moved by -scrollRect.x, -scrollRect.y (renderClipped), the matrices do not have that,
			// so the point moves the other way. They were tested where they would be unscrolled: the
			// stylus hit the wrong child (code scan KS-65)
			var qx:Number = x, qy:Number = y;
			if (c.scrollRect != null) {
				var at:Point = c.globalToLocal(new Point(x, y));
				if (at.x < 0 || at.y < 0 || at.x >= c.scrollRect.width || at.y >= c.scrollRect.height)
					return null;
				var moved:Point = c.localToGlobal(new Point(at.x + c.scrollRect.x, at.y + c.scrollRect.y));
				qx = moved.x;
				qy = moved.y;
			}
			if (c.mask != null && !c.mask.hitTestPoint(x, y))
				return null;
			var hit:InteractiveObject = null;
			if (c is DisplayObjectContainer) {
				var box:DisplayObjectContainer = DisplayObjectContainer(c);
				var inner:InteractiveObject = box.mouseTargetAt(qx, qy);
				if (inner != null)
					hit = box.mouseChildren ? inner : box;
				else if (box.passedUp)
					passedUp = true;
			} else if (c.mouseHitTest(qx, qy)) {
				hit = c is InteractiveObject ? InteractiveObject(c) : this;
				if (takesMouse != null && !takesMouse(hit))
					return null;
			}
			if (hit != null) {
				if (hit.mouseEnabled)
					return hit;
				passedUp = true;
			}
			return null;
		}

		// flash.display.DisplayObjectContainer.getObjectsUnderPoint: every object whose hit box covers
		// the stage point (visible and mask are not checked), in drawing order; a child comes before
		// the objects inside it
		public function getObjectsUnderPoint(point:Point):Array
		{
			var out:Array = [];
			if (isFinite(point.x) && isFinite(point.y))
				underHere(out, point.x, point.y);
			return out;
		}

		override internal function underChildren(out:Array, x:Number, y:Number, a:Number, b:Number, c:Number, d:Number, tx:Number, ty:Number):void
		{
			for (var i:int = 0; i < _children.length; i++)
				(_children[i] as DisplayObject).underInto(out, x, y, a, b, c, d, tx, ty);
		}

		// objects of another site's SWF that getObjectsUnderPoint leaves out: there is none here
		public function areInaccessibleObjectsUnderPoint(point:Point):Boolean
		{
			return false;
		}

		// every MovieClip in it, however deep, and itself when it is one
		public function stopAllMovieClips():void
		{
			if (this is MovieClip)
				MovieClip(this).stop();
			for (var i:int = 0; i < _children.length; i++) {
				var c:DisplayObjectContainer = _children[i] as DisplayObjectContainer;
				if (c != null)
					c.stopAllMovieClips();
			}
		}

		// the document class joins the stage while it is made (DisplayObject.adoptingStage): no events then,
		// its own children made in its constructor already got theirs (they were added to the stage)
		public function adoptDocument(child:DisplayObject):void
		{
			_children.push(child);
			childListChanged();
			child._parent = this;
		}

		// a timeline-placed symbol joins its container while its constructor is made (DisplayObject.adoptingParent,
		// SwfTimeline.create): no events until SwfClip.insert puts it at its depth
		// its constructor sees its place too (arriving): Demons vs Fairyland's tiles work out their centre there, and its
		// buttons keep the x and y they read. It was 0,0: the towers' soldiers stood in the corner, no tower shot (2027-01-01)
		internal static var arriving:SwfPlace;

		internal function adoptTimeline(child:DisplayObject):void
		{
			var e:SwfPlace = arriving;
			arriving = null;
			if (e != null) {
				child.x = e.tx;
				child.y = e.ty;
				// (past the class's own setters: its constructor has not made what they use)
				child.placeEarly(e.a, e.b, e.c, e.d);
			}
			_children.push(child);
			childListChanged();
			child._parent = this;
		}

		// SwfClip.insert: the object was adopted before its constructor; insert puts it at its depth now (addChildAt
		// dispatches the ADDED events)
		internal function detachTimeline(child:DisplayObject):void
		{
			if (child._parent != this)
				return;
			var at:int = _children.indexOf(child);
			if (at >= 0)
				_children.splice(at, 1);
			childListChanged();
			child._parent = null;
		}

		// After the document class's constructor (the platform calls it): the document class itself gets ADDED and
		// ADDED_TO_STAGE once, as a Flash program expects (Big Pixel Racing's preloader and its Main wait for
		// ADDED_TO_STAGE in their constructors, with no `if (stage)` before it).
		public function documentReady(doc:DisplayObject):void
		{
			if (doc == null || doc._parent != this)
				return;
			if (doc.hasEventListener(Event.ADDED))
				doc.dispatchEvent(new Event(Event.ADDED, true));
			if (doc._parent == this && nativeStage() != null && doc.hasEventListener(Event.ADDED_TO_STAGE))
				doc.dispatchEvent(new Event(Event.ADDED_TO_STAGE));
		}

		public function addChild(child:DisplayObject):DisplayObject
		{
			var at:int = _children.length;
			if (child != null && child._parent == this)
				at--;
			return addChildAt(child, at);
		}

		public function addChildAt(child:DisplayObject, index:int):DisplayObject
		{
			if (child == null)
				throw new TypeError("Error #2007: Parameter child must be non-null.", 2007);
			if (child is Stage)
				throw new ArgumentError("Error #3783: A Stage object cannot be added as the child of another object.", 3783);
			if (child == this)
				throw new ArgumentError("Error #2024: An object cannot be added as a child of itself.", 2024);
			for (var p:DisplayObjectContainer = _parent; p != null; p = p._parent)
				if (p == child)
					throw new ArgumentError("Error #2150: An object cannot be added as a child to one of it's children (or children's children, etc.).", 2150);
			if (child._parent == this) {
				if (index < 0 || index >= _children.length)
					throw new RangeError("Error #2006: The supplied index is out of bounds.", 2006);
				_children.splice(_children.indexOf(child), 1);
				_children.splice(index, 0, child);
				return child;
			}
			if (index < 0 || index > _children.length)
				throw new RangeError("Error #2006: The supplied index is out of bounds.", 2006);
			if (child._parent != null)
				child._parent.removeChild(child);
			_children.splice(index, 0, child);
			childListChanged();
			child._parent = this;
			if (EventDispatcher.hasAnyListener(Event.ADDED))
				child.dispatchEvent(new Event(Event.ADDED, true));
			// an ADDED listener may have moved the child: off the stage it gets no ADDED_TO_STAGE, and
			// moved to another container that one's addChild sent it already (audit EKT-08, 2026-11-25)
			if (child._parent == this && EventDispatcher.hasAnyListener(Event.ADDED_TO_STAGE) && nativeStage() != null)
				broadcastTree(child, Event.ADDED_TO_STAGE);
			return child;
		}

		// the event to o, then to each descendant of o (depth first, in child order)
		public static function broadcastTree(o:DisplayObject, type:String):void
		{
			if (o.hasEventListener(type))
				o.dispatchEvent(new Event(type));
			var c:DisplayObjectContainer = o as DisplayObjectContainer;
			if (c == null || c._children.length == 0)
				return;
			var now:Array = c._children.slice();
			for (var i:int = 0; i < now.length; i++)
				broadcastTree(now[i], type);
		}

		public function removeChild(child:DisplayObject):DisplayObject
		{
			var i:int = child == null ? -1 : _children.indexOf(child);
			if (i < 0)
				throw new ArgumentError("Error #2025: The supplied DisplayObject must be a child of the caller.", 2025);
			return removeChildAt(i);
		}

		public function removeChildAt(index:int):DisplayObject
		{
			if (index < 0 || index >= _children.length)
				throw new RangeError("Error #2006: The supplied index is out of bounds.", 2006);
			var child:DisplayObject = _children[index];
			if (EventDispatcher.hasAnyListener(Event.REMOVED))
				child.dispatchEvent(new Event(Event.REMOVED, true));
			if (EventDispatcher.hasAnyListener(Event.REMOVED_FROM_STAGE) && nativeStage() != null)
				broadcastTree(child, Event.REMOVED_FROM_STAGE);
			index = _children.indexOf(child); // a listener may have moved it
			if (index >= 0) {
				_children.splice(index, 1);
				childListChanged();
				child._parent = null;
			}
			return child;
		}

		public function removeChildren(beginIndex:int = 0, endIndex:int = 2147483647):void
		{
			// with the default endIndex a beginIndex that names no child (past the last, or negative) removes nothing:
			// Ruffle does not throw there (audit RF-09)
			if (endIndex == 2147483647) {
				if (beginIndex < 0 || beginIndex >= _children.length)
					return;
				endIndex = _children.length - 1;
			}
			if (_children.length == 0 && beginIndex == 0)
				return;
			if (beginIndex < 0 || endIndex < beginIndex || endIndex >= _children.length)
				throw new RangeError("Error #2006: The supplied index is out of bounds.", 2006);
			// the children to remove are taken first: a REMOVED listener that adds, moves or removes children
			// does not change which ones go
			var gone:Array = _children.slice(beginIndex, endIndex + 1);
			for (var i:int = gone.length - 1; i >= 0; i--) {
				var child:DisplayObject = gone[i];
				if (child._parent == this)
					removeChild(child);
			}
		}

		public function getChildAt(index:int):DisplayObject
		{
			if (index < 0 || index >= _children.length)
				throw new RangeError("Error #2006: The supplied index is out of bounds.", 2006);
			return _children[index];
		}

		public function getChildByName(name:String):DisplayObject
		{
			for (var i:int = 0; i < _children.length; i++)
				if ((_children[i] as DisplayObject).name == name)
					return _children[i];
			return null;
		}

		public function getChildIndex(child:DisplayObject):int
		{
			var i:int = _children.indexOf(child);
			if (i < 0)
				throw new ArgumentError("Error #2025: The supplied DisplayObject must be a child of the caller.", 2025);
			return i;
		}

		public function setChildIndex(child:DisplayObject, index:int):void
		{
			// Flash looks at the child being null, then at the index, then at whose child it is
			if (child == null)
				throw new TypeError("Error #2007: Parameter child must be non-null.", 2007);
			if (index < 0 || index >= _children.length)
				throw new RangeError("Error #2006: The supplied index is out of bounds.", 2006);
			var i:int = getChildIndex(child);
			_children.splice(i, 1);
			_children.splice(index, 0, child);
		}

		public function swapChildrenAt(index1:int, index2:int):void
		{
			if (index1 < 0 || index1 >= _children.length || index2 < 0 || index2 >= _children.length)
				throw new RangeError("Error #2006: The supplied index is out of bounds.", 2006);
			var t:DisplayObject = _children[index1];
			_children[index1] = _children[index2];
			_children[index2] = t;
		}

		public function swapChildren(child1:DisplayObject, child2:DisplayObject):void
		{
			swapChildrenAt(getChildIndex(child1), getChildIndex(child2));
		}

		public function contains(child:DisplayObject):Boolean
		{
			if (child == null)
				throw new TypeError("Error #2007: Parameter child must be non-null.", 2007);
			for (var o:DisplayObject = child; o != null; o = o._parent)
				if (o == this)
					return true;
			return false;
		}

		// DisplayObject.sigOf: the container's own look, then the children in order
		// one child that is a rectangle, and nothing else
		override public function solidRect():Array
		{
			var only:DisplayObject = null;
			for each (var c:DisplayObject in _children) {
				if (c.isMaskObject()) // (asMask: how transparent it is does not count)
					continue;
				if (only != null)
					return null;
				only = c;
			}
			return only == null ? null : only.solidInParent();
		}

		override public function sigOf(h:Number):Number
		{
			h = sigBase(h);
			return sigBad ? h : sigChildren(h);
		}

		public function sigChildren(h:Number):Number
		{
			return sigRange(h * 0.97 + _children.length * 1.9, 0, _children.length);
		}

		// the children from up to (not including) to
		public function sigRange(h:Number, from:int, to:int):Number
		{
			for (var i:int = from; i < to; i++) {
				var c:DisplayObject = _children[i];
				if ((!asMask && (!c.visible || c.alpha <= 0)) || c.isMaskObject()) {
					h = h * 0.97 + 7.7; // not drawn (renderTree skips these): only that it is not
					continue;
				}
				if (!isNaN(c.stereoDepth))
					sigBad = true; // a depth of its own: one picture of the run would have one for all of them
				else
					h = c.sigOf(h);
				if (sigBad)
					return h;
			}
			return h;
		}

		// the rectangle (xmin, ymin, xmax, ymax) the children from up to to cover, in this object's space; null: none
		public function rangeBounds(from:int, to:int):Array
		{
			var r:Array = null;
			for (var i:int = from; i < to; i++) {
				var c:DisplayObject = _children[i];
				if (!c.visible || c.alpha <= 0 || c.isMaskObject())
					continue;
				var b:Rectangle = c.getBounds(this);
				if (b.width <= 0 && b.height <= 0)
					continue;
				if (r == null)
					r = [b.x, b.y, b.right, b.bottom];
				else {
					r[0] = Math.min(r[0], b.x);
					r[1] = Math.min(r[1], b.y);
					r[2] = Math.max(r[2], b.right);
					r[3] = Math.max(r[3], b.bottom);
				}
			}
			return r;
		}

		override public function renderTree(target:BitmapData, m:Matrix, ct:ColorTransform):void
		{
			var above:String = blendFromAbove;
			if (blendMode != "normal" && blendMode != "layer" && blendDone != this)
				blendFromAbove = blendMode;
			drawContent(target, m, ct);
			renderRange(target, m, ct, 0, _children.length);
			blendFromAbove = above;
		}

		// DisplayObject.renderBlended: where the children that cut are to be seen. false: there is none
		override public function renderLayered(target:BitmapData, m:Matrix, ct:ColorTransform):Boolean
		{
			var l:Number = Infinity, t:Number = Infinity, r:Number = -Infinity, b:Number = -Infinity;
			var any:Boolean = false;
			for (var i:int = 0; i < _children.length; i++) {
				var c:DisplayObject = _children[i];
				if ((c.blendMode != "erase" && c.blendMode != "alpha") || !c.visible || c.alpha <= 0 || c.isMaskObject())
					continue;
				var cm:Matrix = c.matrixInTo(m, new Matrix());
				var at:Array = c.boundsThrough([cm.a, cm.b, cm.c, cm.d, cm.tx, cm.ty]);
				if (at == null)
					continue;
				any = true;
				l = Math.min(l, at[0]);
				t = Math.min(t, at[1]);
				r = Math.max(r, at[2]);
				b = Math.max(b, at[3]);
			}
			if (any)
				renderGroup(target, m, ct, l, t, r, b);
			return any;
		}

		// the children from up to to, as renderTree draws them (the caller has set blendFromAbove)
		public function renderRange(target:BitmapData, m:Matrix, ct:ColorTransform, from:int, to:int):void
		{
			if (from >= to || from >= _children.length)
				return;
			var depth:int = DisplayObject._rDepth;
			var cm:Matrix = DisplayObject.renderScratchM(depth);
			var cct:ColorTransform = DisplayObject.renderScratchCT(depth);
			DisplayObject._rDepth = depth + 1;
			for (var i:int = from; i < to && i < _children.length; i++) {
				var c:DisplayObject = _children[i];
				if ((!asMask && (!c.visible || c.alpha <= 0)) || c.isMaskObject())
					continue; // an object that is another's mask is not drawn itself (Flash)
				var nm:Matrix = c.matrixInTo(m, cm);
				var nct:ColorTransform = asMask ? null : c.childCTTo(ct, cct);
				var deep:Boolean = !isNaN(c.stereoDepth);
				var was:int = deep ? NativePicture.stereoEnter(c.stereoDepth) : 0;
				if (c.scrollRect != null || c.mask != null)
					c.renderClipped(target, nm, nct);
				else if (c.ownFilters.length > 0)
					c.renderFiltered(target, nm, nct);
				else if (c.blendMode == "normal" || !c.renderBlended(target, nm, nct))
					c.renderTree(target, nm, nct);
				if (deep)
					NativePicture.stereoLeave(was);
			}
			DisplayObject._rDepth = depth;
		}

		// the content and every child (DisplayObject: bounds without Arrays)
		override public function addBounds(a:Number, b:Number, c:Number, d:Number, tx:Number, ty:Number):void
		{
			if (_children.length == 0)
				super.addBounds(a, b, c, d, tx, ty);
			else
				accOutline(outline(), a, b, c, d, tx, ty);
		}

		override public function filterReach(x:int, y:int):void
		{
			super.filterReach(x, y);
			x += reachOwn(true);
			y += reachOwn(false);
			for (var i:int = 0; i < _children.length; i++) {
				var c:DisplayObject = _children[i] as DisplayObject;
				if (c != null && c.visible)
					c.filterReach(x, y);
			}
		}

		override public function addPoints(to:Vector.<Number>, a:Number, b:Number, c:Number, d:Number, tx:Number, ty:Number):void
		{
			if (_children.length == 0)
				super.addPoints(to, a, b, c, d, tx, ty);
			else
				GraphicsRaster.pointsAdd(to, outline(), a, b, c, d, tx, ty);
		}

		/* THE OUTLINE OF THE CONTENT, IN THIS CONTAINER'S OWN SPACE. The bounds of a tree went down to every leaf each time they were asked
		   for (width, getBounds, hitTestObject), and any change anywhere on the stage made all of them old: nearly half of Alter's frame,
		   whose physics asks for the boxes of its bodies hundreds of times a frame while some of them move (Azahar, 2026-12-23). A container
		   keeps the corners of its content instead. They get old only when something inside it changes; when it is moved, turned or scaled
		   itself, or something it is in, the few corners go through the new matrix (flash/raster.c GraphicsRaster_pointsFew, T_Outline). */
		private var _outline:Vector.<Number>;
		private var _outlineAt:uint;
		/* ONE CHILD MOVES, THE OTHERS STAND: the outline of those that stand is kept too, and only the lively ones are added to it anew.
		   Each of Alter's 19 sections has some figure that breathes among up to 106 children, and the player is tested against every
		   section: up to 1085 corners were gathered and reduced for each, in every frame (Azahar, 2026-12-24) */
		private static const STILL_LEAST:int = 6; // children
		private static const STILL_TURNS:int = 240; // so often it is used, then who moves is found out anew
		private var _still:Vector.<Number>;
		private var _stillTurns:int = 0;
		private function childListChanged():void
		{
			_still = null;
			GraphicsRaster.shownChildren(this);
		}

		private function outline():Vector.<Number>
		{
			if (_outline != null && insideHolds(_outlineAt))
				return _outline;
			insideHolds(0); // (looks at what was written until now)
			var at:uint = shownNow();
			var out:Vector.<Number> = GraphicsRaster.pointsNew(); // (a new one: the old may be in use around this call)
			super.addPoints(out, 1, 0, 0, 1, 0, 0);
			var i:int, n:int = _children.length;
			var parts:Boolean = n >= STILL_LEAST && _outline != null && allSeen(_outlineAt);
			if (parts) {
				findStill();
				GraphicsRaster.pointsAdd(out, _still, 1, 0, 0, 1, 0, 0);
			} else {
				_still = null;
			}
			for (i = 0; i < n; i++) {
				var o:DisplayObject = _children[i];
				if (!parts || o.lively)
					o.addPointsAsChild(out, 1, 0, 0, 1, 0, 0);
			}
			GraphicsRaster.pointsFew(out);
			_outline = out;
			_outlineAt = at;
			return out;
		}

		// _still: the outline of the children that did not change since the last outline and were not lively before
		private function findStill():void
		{
			var i:int, n:int = _children.length, o:DisplayObject;
			var anew:Boolean = _still == null || ++_stillTurns >= STILL_TURNS;
			for (i = 0; i < n; i++) {
				o = _children[i];
				var changed:Boolean = o.changedSince(_outlineAt);
				if (anew)
					o.lively = changed || (_still == null && o.lively);
				else if (changed && !o.lively) {
					o.lively = true;
					_still = null;
				}
			}
			if (_still != null && !anew)
				return;
			var still:Vector.<Number> = GraphicsRaster.pointsNew();
			for (i = 0; i < n; i++) {
				o = _children[i];
				if (!o.lively)
					o.addPointsAsChild(still, 1, 0, 0, 1, 0, 0);
			}
			GraphicsRaster.pointsFew(still);
			_still = still;
			_stillTurns = 0;
		}
	}
}
