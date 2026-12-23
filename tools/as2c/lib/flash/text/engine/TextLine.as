// flash.text.engine.TextLine: one line of a TextBlock (createTextLine makes it). Its y is the baseline: the letters are above it.
// An atom is one character here. ADAPTATION: one letter after the other from left to right (bidiLevel, textRotation and lineRotation
// change nothing).
package flash.text.engine
{
	import flash.display.DisplayObject;
	import flash.display.DisplayObjectContainer;
	import flash.events.MouseEvent;
	import flash.geom.Point;
	import flash.geom.Rectangle;
	import flash.text.TextRender;

	public final class TextLine extends DisplayObjectContainer
	{
		public static const MAX_LINE_WIDTH:int = 1000000;

		// by atom: its character, element, left edge, width
		private var _chars:String = "";
		private var _elements:Array = [];
		private var _x:Array = [];
		private var _w:Array = [];
		private var _shown:int = 0;       // the atoms without the spaces and breaks at the end
		private var _begin:int = 0;
		private var _ascent:Number = 0;
		private var _descent:Number = 0;
		private var _width:Number = 0;
		private var _natural:Number = 0;
		private var _specified:Number = 0;
		private var _regions:Vector.<TextLineMirrorRegion>;
		private var _under:TextLineMirrorRegion; // the pointer is on it
		public var _block:TextBlock;      // (TextBlock links the lines)
		public var _next:TextLine;
		public var _previous:TextLine;
		public var _validity:String = "valid";
		public var userData:*;

		public function TextLine()
		{
			super();
		}

		// a graphic's or a letter's own width; the spacing the format adds is in it
		public static function widthOf(element:ContentElement, char:String):Number
		{
			if (element is GraphicElement)
				return (element as GraphicElement).elementWidth;
			var f:ElementFormat = element.elementFormat;
			return char.charCodeAt(0) < 32 ? 0 : TextRender.advanceText(f.fontDescription.fontName, f.fontSize, f.cased(char)) + f.trackingLeft + f.trackingRight;
		}

		// chars: the line's characters; elements: whose each is; x, w: where each is and how wide (TextBlock.createTextLine)
		public function build(block:TextBlock, begin:int, chars:String, elements:Array, x:Array, w:Array, shown:int, natural:Number, specified:Number):void
		{
			while (numChildren > 0)
				removeChildAt(0);
			_block = block;
			_begin = begin;
			_chars = chars;
			_elements = elements;
			_x = x;
			_w = w;
			_shown = shown;
			_natural = natural;
			_specified = specified;
			_width = shown > 0 ? x[shown - 1] + w[shown - 1] : 0;
			_ascent = _descent = 0;
			_regions = null;
			_under = null;
			var letters:TextLineLetters = new TextLineLetters(), i:int, zero:Number;
			for (i = 0; i < chars.length; i++) {
				_ascent = Math.max(_ascent, up(i) - shift(i));
				_descent = Math.max(_descent, down(i) + shift(i));
			}
			zero = place(block.baselineZero);
			_ascent += zero;
			_descent -= zero;
			for (i = 0; i < shown;) {
				var e:ContentElement = elements[i], to:int = i + 1;
				if (e is GraphicElement) {
					var g:DisplayObject = (e as GraphicElement).graphic;
					if (g != null) {
						g.x = x[i];
						g.y = shift(i) - (e as GraphicElement).elementHeight - zero;
						addChild(g);
					}
				} else {
					// letters that follow each other without a gap (justified: from space to space) are drawn together
					var tracked:Boolean = e.elementFormat.trackingLeft != 0 || e.elementFormat.trackingRight != 0;
					while (to < shown && elements[to] == e && !tracked && Math.abs(x[to] - x[to - 1] - widthOf(e, chars.charAt(to - 1))) < 0.01)
						to++;
					letters.parts.push([e.elementFormat.cased(chars.substring(i, to)), e.elementFormat, x[i] + e.elementFormat.trackingLeft,
						shift(i) - up(i) - zero]);
				}
				i = to;
			}
			if (letters.parts.length > 0) {
				letters.right = _width;
				letters.top = -_ascent;
				letters.bottom = _descent;
				addChildAt(letters, 0);
			}
			mirror();
			_validity = TextLineValidity.VALID;
		}

		private function up(i:int):Number
		{
			var e:ContentElement = _elements[i];
			return e is GraphicElement ? (e as GraphicElement).elementHeight : TextRender.ascent(e.elementFormat.fontDescription.fontName, e.elementFormat.fontSize);
		}

		private function down(i:int):Number
		{
			var e:ContentElement = _elements[i];
			return e is GraphicElement ? 0 : TextRender.descent(e.elementFormat.fontDescription.fontName, e.elementFormat.fontSize);
		}

		private function shift(i:int):Number
		{
			var f:ElementFormat = (_elements[i] as ContentElement).elementFormat;
			return f == null ? 0 : f.baselineShift;
		}

		// a baseline's place below the letters' own
		private function place(baseline:String):Number
		{
			switch (baseline) {
			case TextBaseline.ASCENT:
			case TextBaseline.IDEOGRAPHIC_TOP:
				return -_ascent;
			case TextBaseline.DESCENT:
			case TextBaseline.IDEOGRAPHIC_BOTTOM:
				return _descent;
			case TextBaseline.IDEOGRAPHIC_CENTER:
				return (_descent - _ascent) / 2;
			default:
				return 0;
			}
		}

		public function getBaselinePosition(baseline:String):Number { return place(baseline); }

		public function get textBlock():TextBlock { return _block; }
		public function get nextLine():TextLine { return _next; }
		public function get previousLine():TextLine { return _previous; }
		public function get validity():String { return _validity; }
		public function set validity(value:String):void { _validity = value; }
		public function get textBlockBeginIndex():int { return _begin; }
		public function get rawTextLength():int { return _chars.length; }
		public function get atomCount():int { return _chars.length; }
		public function get specifiedWidth():Number { return _specified; }
		public function get textWidth():Number { return _width; }
		public function get unjustifiedTextWidth():Number { return _natural; }
		public function get ascent():Number { return _ascent; }
		public function get descent():Number { return _descent; }
		public function get textHeight():Number { return _ascent + _descent; }
		public function get totalAscent():Number { return _ascent; }
		public function get totalDescent():Number { return _descent; }
		public function get totalHeight():Number { return _ascent + _descent; }
		public function get hasTabs():Boolean { return _chars.indexOf("\t") >= 0; }
		public function get hasGraphicElement():Boolean
		{
			for each (var e:ContentElement in _elements)
				if (e is GraphicElement)
					return true;
			return false;
		}

		private function atom(index:int):int
		{
			if (index < 0 || index >= _chars.length)
				throw new RangeError("Error #2006: The supplied index is out of bounds.", 2006);
			return index;
		}

		public function getAtomBounds(atomIndex:int):Rectangle
		{
			var i:int = atom(atomIndex), top:Number = shift(i) - up(i) - place(_block != null ? _block.baselineZero : TextBaseline.ROMAN);
			return new Rectangle(_x[i], top, _w[i], up(i) + down(i));
		}

		public function getAtomCenter(atomIndex:int):Number { return _x[atom(atomIndex)] + _w[atomIndex] / 2; }
		public function getAtomBidiLevel(atomIndex:int):int { atom(atomIndex); return 0; }
		public function getAtomTextRotation(atomIndex:int):String { atom(atomIndex); return TextRotation.ROTATE_0; }
		public function getAtomTextBlockBeginIndex(atomIndex:int):int { return _begin + atom(atomIndex); }
		public function getAtomTextBlockEndIndex(atomIndex:int):int { return _begin + atom(atomIndex) + 1; }
		public function getAtomIndexAtCharIndex(charIndex:int):int
		{
			return charIndex >= _begin && charIndex < _begin + _chars.length ? charIndex - _begin : -1;
		}

		public function getAtomGraphic(atomIndex:int):DisplayObject
		{
			var g:GraphicElement = _elements[atom(atomIndex)] as GraphicElement;
			return g != null ? g.graphic : null;
		}

		// a word, a run of spaces or one other character begins there
		public function getAtomWordBoundaryOnLeft(atomIndex:int):Boolean
		{
			return atom(atomIndex) == 0 || TextBlock.wordBegins(_chars, atomIndex);
		}

		// the atom under a point of the stage, -1: none
		public function getAtomIndexAtPoint(stageX:Number, stageY:Number):int
		{
			var p:Point = globalToLocal(new Point(stageX, stageY));
			for (var i:int = 0; i < _chars.length; i++)
				if (getAtomBounds(i).containsPoint(p))
					return i;
			return -1;
		}

		public function flushAtomData():void {}
		public function dump():String { return "<line>" + _chars + "</line>"; }

		// ---- event mirrors: the part of each element that has one
		public function get mirrorRegions():Vector.<TextLineMirrorRegion> { return _regions; }

		public function getMirrorRegion(mirror:*):TextLineMirrorRegion
		{
			for (var i:int = 0; _regions != null && i < _regions.length; i++)
				if (_regions[i].mirror == mirror)
					return _regions[i];
			return null;
		}

		private function mirror():void
		{
			for (var i:int = 0; i < _shown;) {
				var e:ContentElement = _elements[i], box:Rectangle = getAtomBounds(i);
				for (i++; i < _shown && _elements[i] == e; i++)
					box = box.union(getAtomBounds(i));
				if (e.eventMirror == null)
					continue;
				var r:TextLineMirrorRegion = new TextLineMirrorRegion(this, e, box);
				if (_regions == null) {
					_regions = new Vector.<TextLineMirrorRegion>();
					for each (var type:String in [MouseEvent.CLICK, MouseEvent.MOUSE_DOWN, MouseEvent.MOUSE_UP, MouseEvent.MOUSE_MOVE, MouseEvent.ROLL_OUT])
						addEventListener(type, pointer);
				} else {
					r._previous = _regions[_regions.length - 1];
					r._previous._next = r;
				}
				_regions.push(r);
			}
		}

		private function pointer(e:MouseEvent):void
		{
			var at:TextLineMirrorRegion = null;
			for (var i:int = 0; _regions != null && e.type != MouseEvent.ROLL_OUT && i < _regions.length; i++)
				if (_regions[i].bounds.contains(mouseX, mouseY))
					at = _regions[i];
			if (at != _under) {
				tell(_under, MouseEvent.MOUSE_OUT, e);
				tell(_under, MouseEvent.ROLL_OUT, e);
				_under = at;
				tell(at, MouseEvent.MOUSE_OVER, e);
				tell(at, MouseEvent.ROLL_OVER, e);
			}
			if (e.type != MouseEvent.ROLL_OUT)
				tell(at, e.type, e);
		}

		private static function tell(region:TextLineMirrorRegion, type:String, e:MouseEvent):void
		{
			if (region != null)
				region.mirror.dispatchEvent(new MouseEvent(type, false, false, e.localX, e.localY, e.relatedObject, e.ctrlKey, e.altKey, e.shiftKey, e.buttonDown));
		}
	}
}
