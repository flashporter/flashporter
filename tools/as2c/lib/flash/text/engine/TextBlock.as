// flash.text.engine.TextBlock: a paragraph that is broken into TextLines (the Flash Text Engine). A line is measured and drawn with the
// same letters as a TextField (flash/text.c).
package flash.text.engine
{
	public final class TextBlock
	{
		public var applyNonLinearFontScaling:Boolean = true;
		public var baselineFontDescription:FontDescription = null;
		public var baselineFontSize:Number = 12;
		public var baselineZero:String;
		public var bidiLevel:int;
		public var lineRotation:String;
		public var userData:*;
		private var _content:ContentElement;
		private var _tabStops:Vector.<TabStop>;
		private var _justifier:TextJustifier;
		private var _first:TextLine;
		private var _last:TextLine;
		private var _result:String = null;
		private var _text:String;    // the content's characters, null: to be read again
		private var _leaves:Array;   // [element, the end of its characters]

		public function TextBlock(content:ContentElement = null, tabStops:Vector.<TabStop> = null, textJustifier:TextJustifier = null,
			lineRotation:String = "rotate0", baselineZero:String = "roman", bidiLevel:int = 0, applyNonLinearFontScaling:Boolean = true,
			baselineFontDescription:FontDescription = null, baselineFontSize:Number = 12)
		{
			_tabStops = tabStops;
			_justifier = textJustifier != null ? textJustifier : new SpaceJustifier();
			this.lineRotation = lineRotation;
			this.baselineZero = baselineZero;
			this.bidiLevel = bidiLevel;
			this.applyNonLinearFontScaling = applyNonLinearFontScaling;
			this.baselineFontDescription = baselineFontDescription;
			this.baselineFontSize = baselineFontSize;
			if (content != null)
				this.content = content;
		}

		public function get content():ContentElement { return _content; }
		public function set content(value:ContentElement):void
		{
			if (value == _content)
				return;
			if (value != null && (value._group != null || value._block != null))
				throw new ArgumentError("Error #2004: One of the parameters is invalid.", 2004);
			if (_content != null)
				_content._block = null;
			_content = value;
			if (value != null)
				value._block = this;
			contentChanged(0);
		}

		// a copy, as from Flash
		public function get textJustifier():TextJustifier { return _justifier.clone(); }
		public function set textJustifier(value:TextJustifier):void
		{
			_justifier = value != null ? value.clone() : new SpaceJustifier();
			contentChanged(0);
		}

		public function get tabStops():Vector.<TabStop> { return _tabStops; }
		public function set tabStops(value:Vector.<TabStop>):void
		{
			_tabStops = value;
			contentChanged(0);
		}

		public function get firstLine():TextLine { return _first; }
		public function get lastLine():TextLine { return _last; }
		public function get textLineCreationResult():String { return _result; }

		public function get firstInvalidLine():TextLine
		{
			for (var l:TextLine = _first; l != null; l = l._next)
				if (l._validity != TextLineValidity.VALID)
					return l;
			return null;
		}

		// the text is another one from its character `at` on: the line with it, and what follows, has to be made again. (A line ends where the
		// next word had no room, so the line before is not sure either)
		public function contentChanged(at:int):void
		{
			_text = null;
			for (var l:TextLine = _first; l != null; l = l._next)
				if (l.textBlockBeginIndex + l.rawTextLength > at)
					l._validity = TextLineValidity.INVALID;
				else if (l.textBlockBeginIndex + l.rawTextLength == at && l._validity == TextLineValidity.VALID)
					l._validity = TextLineValidity.POSSIBLY_INVALID;
		}

		private function read():void
		{
			if (_text != null)
				return;
			_text = "";
			_leaves = [];
			var all:Array = [];
			if (_content != null)
				_content.leaves(all);
			for each (var e:ContentElement in all) {
				if (e.rawText == null || e.rawText.length == 0)
					continue;
				if (e.elementFormat == null && !(e is GraphicElement))
					e.elementFormat = new ElementFormat();
				_text += e.rawText;
				_leaves.push([e, _text.length]);
			}
		}

		private static function isBreak(code:int):Boolean { return code == 10 || code == 13 || code == 0x2028 || code == 0x2029; }
		private static function isSpace(code:int):Boolean { return code == 32 || code == 9 || code == 0x200B || code == 0x3000; }

		// may a line end after this character
		private static function mayBreak(e:ContentElement, code:int):Boolean
		{
			var how:String = e.elementFormat != null ? e.elementFormat.breakOpportunity : BreakOpportunity.AUTO;
			if (how == BreakOpportunity.NONE)
				return false;
			return how != BreakOpportunity.AUTO || isSpace(code) || code == 45 || code == 0xAD || code >= 0x2E80 && code < 0xD800 || e is GraphicElement;
		}

		// the next line after previousLine (null: the first), as much of the text as fits into width. null: textLineCreationResult says why.
		// lineOffset: how far the line begins from where the tab stops are counted
		public function createTextLine(previousLine:TextLine = null, width:Number = 1000000, lineOffset:Number = 0.0, fitSomething:Boolean = false):TextLine
		{
			return make(new TextLine(), previousLine, width, lineOffset, fitSomething);
		}

		// the same into a line that is no longer needed
		public function recreateTextLine(textLine:TextLine, previousLine:TextLine = null, width:Number = 1000000, lineOffset:Number = 0.0,
			fitSomething:Boolean = false):TextLine
		{
			if (textLine == null || textLine == previousLine)
				throw new ArgumentError("Error #2004: One of the parameters is invalid.", 2004);
			if (textLine._block != null)
				textLine._block.releaseLines(textLine, textLine);
			return make(textLine, previousLine, width, lineOffset, fitSomething);
		}

		private function make(line:TextLine, previousLine:TextLine, width:Number, lineOffset:Number, fitSomething:Boolean):TextLine
		{
			if (!(width >= 0 && width <= TextLine.MAX_LINE_WIDTH) || previousLine != null && previousLine._block != this)
				throw new ArgumentError("Error #2004: One of the parameters is invalid.", 2004);
			read();
			var from:int = previousLine != null ? previousLine.textBlockBeginIndex + previousLine.rawTextLength : 0;
			if (from >= _text.length) {
				_result = TextLineCreationResult.COMPLETE;
				return null;
			}
			var leaf:int = 0, at:Number = 0, end:int = 0, i:int, broken:Boolean = false;
			var elements:Array = [], x:Array = [], w:Array = [];
			_result = TextLineCreationResult.SUCCESS;
			for (i = from; i < _text.length; i++) {
				while (_leaves[leaf][1] <= i)
					leaf++;
				var e:ContentElement = _leaves[leaf][0], code:int = _text.charCodeAt(i);
				var wide:Number = code == 9 ? tab(at + lineOffset, i) : isBreak(code) ? 0 : TextLine.widthOf(e, _text.charAt(i));
				if (at + wide > width && !isSpace(code) && !isBreak(code)) {
					if (end == 0) {
						if (!fitSomething) {
							_result = TextLineCreationResult.INSUFFICIENT_WIDTH;
							return null;
						}
						_result = TextLineCreationResult.EMERGENCY;
						end = Math.max(i, from + 1);
						if (i == from) {
							elements.push(e);
							x.push(at);
							w.push(wide);
						}
					}
					break;
				}
				elements.push(e);
				x.push(at);
				w.push(wide);
				at += wide;
				if (isBreak(code)) {
					broken = true;
					if (code == 13 && _text.charCodeAt(i + 1) == 10) { // (two characters, one break)
						elements.push(e);
						x.push(at);
						w.push(0);
						i++;
					}
					end = i + 1;
					break;
				}
				if (mayBreak(e, code))
					end = i + 1;
			}
			if (i == _text.length)
				end = i;
			var n:int = end - from, shown:int = n;
			elements.length = x.length = w.length = n;
			while (shown > 0 && (isSpace(_text.charCodeAt(from + shown - 1)) || isBreak(_text.charCodeAt(from + shown - 1))))
				shown--;
			var natural:Number = shown > 0 ? x[shown - 1] + w[shown - 1] : 0;
			var how:String = _justifier.lineJustification;
			if (how == LineJustification.ALL_INCLUDING_LAST || how == LineJustification.ALL_BUT_LAST && !broken && end < _text.length ||
				how == LineJustification.ALL_BUT_MANDATORY_BREAK && !broken)
				fill(from, x, w, shown, width - natural);
			line.build(this, from, _text.substring(from, end), elements, x, w, shown, natural, width);
			// what came after the previous line is no longer what follows it
			var old:TextLine = previousLine != null ? previousLine._next : _first;
			for (; old != null && old != line; old = old._next)
				old._validity = TextLineValidity.INVALID;
			line._previous = previousLine;
			line._next = null;
			if (previousLine != null)
				previousLine._next = line;
			else
				_first = line;
			_last = line;
			return line;
		}

		// how wide a tab is that begins there. ADAPTATION: a decimal stop is as an end one; without a stop further on: to the next 48 pixels
		private function tab(at:Number, index:int):Number
		{
			for (var i:int = 0; _tabStops != null && i < _tabStops.length; i++) {
				var stop:TabStop = _tabStops[i];
				if (stop.position <= at)
					continue;
				if (stop.alignment == TabAlignment.START)
					return stop.position - at;
				// the text up to the next tab or the end ends at the stop, or has its middle there
				var after:Number = 0, leaf:int = 0;
				for (var k:int = index + 1; k < _text.length && _text.charCodeAt(k) != 9 && !isBreak(_text.charCodeAt(k)); k++) {
					while (_leaves[leaf][1] <= k)
						leaf++;
					after += TextLine.widthOf(_leaves[leaf][0], _text.charAt(k));
				}
				return Math.max(0, stop.position - at - (stop.alignment == TabAlignment.CENTER ? after / 2 : after));
			}
			return 48 - at % 48;
		}

		// the room that is left goes to the spaces, or behind every character but the last
		private function fill(from:int, x:Array, w:Array, shown:int, room:Number):void
		{
			var i:int, places:int = 0;
			for (i = 0; i < shown - 1; i++)
				if (_justifier.everywhere || isSpace(_text.charCodeAt(from + i)))
					places++;
			if (places == 0 || room <= 0)
				return;
			var moved:Number = 0;
			for (i = 0; i < x.length; i++) {
				x[i] += moved;
				if (i < shown - 1 && (_justifier.everywhere || isSpace(_text.charCodeAt(from + i)))) {
					w[i] += room / places;
					moved += room / places;
				}
			}
		}

		// these lines are the program's from here on: they stay as they are and belong to no block
		public function releaseLines(firstLine:TextLine, lastLine:TextLine):void
		{
			if (firstLine == null || lastLine == null)
				return;
			var before:TextLine = firstLine._previous, after:TextLine = lastLine._next, stop:TextLine = after;
			for (var l:TextLine = firstLine; l != null && l != stop;) {
				var next:TextLine = l._next;
				l._block = null;
				l._next = l._previous = null;
				l._validity = TextLineValidity.STATIC;
				l = next;
			}
			if (before != null)
				before._next = after;
			else
				_first = after;
			if (after != null)
				after._previous = before;
			else
				_last = before;
		}

		public function releaseLineCreationData():void {}

		public function getTextLineAtCharIndex(charIndex:int):TextLine
		{
			for (var l:TextLine = _first; l != null; l = l._next)
				if (l.getAtomIndexAtCharIndex(charIndex) >= 0)
					return l;
			return null;
		}

		private static function isLetter(code:int):Boolean
		{
			return code >= 48 && code < 58 || code >= 65 && code < 91 || code >= 97 && code < 123 || code == 39 || code == 95 || code > 0xBF && code < 0x2000;
		}

		// does something else begin at `at` than what is before it: a word, a run of spaces, any other character
		public static function wordBegins(text:String, at:int):Boolean
		{
			var a:int = text.charCodeAt(at - 1), b:int = text.charCodeAt(at);
			return !(isLetter(a) && isLetter(b) || isSpace(a) && isSpace(b));
		}

		private function inside(index:int):void
		{
			read();
			if (index < 0 || index > _text.length)
				throw new RangeError("Error #2006: The supplied index is out of bounds.", 2006);
		}

		public function findNextAtomBoundary(afterCharIndex:int):int
		{
			inside(afterCharIndex);
			return Math.min(_text.length, afterCharIndex + 1);
		}

		public function findPreviousAtomBoundary(beforeCharIndex:int):int
		{
			inside(beforeCharIndex);
			return Math.max(0, beforeCharIndex - 1);
		}

		public function findNextWordBoundary(afterCharIndex:int):int
		{
			inside(afterCharIndex);
			var i:int = afterCharIndex + 1;
			while (i < _text.length && !wordBegins(_text, i))
				i++;
			return Math.min(i, _text.length);
		}

		public function findPreviousWordBoundary(beforeCharIndex:int):int
		{
			inside(beforeCharIndex);
			var i:int = beforeCharIndex - 1;
			while (i > 0 && !wordBegins(_text, i))
				i--;
			return Math.max(i, 0);
		}

		public function dump():String
		{
			var out:String = "<block>";
			for (var l:TextLine = _first; l != null; l = l._next)
				out += l.dump();
			return out + "</block>";
		}
	}
}
