// flash.text.TextField written in AS3 (tools/as2c/lib). Layout here, glyphs from the engine
// (TextRender: flash/text.c, the game's fonts rasterised by tools/port.py). Rules from the Flash
// documentation:
// * a 2-pixel gutter on every side; width / height 100 by default;
// * lines break at "\n" / "\r" (and <br> / </p> in htmlText); with wordWrap also between words
//   that do not fit in width - 4;
// * autoSize LEFT / CENTER / RIGHT: the field takes textWidth + 4 x textHeight + 4, anchored on
//   that side; NONE keeps its size;
// * textWidth: the widest line; textHeight: the lines' heights;
// * setTextFormat without a range, or over the whole text, sets the format of the whole text;
//   defaultTextFormat is used for text set later.
// ADAPTATION: one format for the whole text (a range smaller than the text changes the whole text
// too); bold / italic / underline are not drawn differently; only ASCII glyphs are drawn.
package flash.text
{
	import flash.display.BitmapData;
	import flash.display.InteractiveObject;
	import flash.events.Event;
	import flash.events.KeyboardEvent;
	import flash.events.MouseEvent;
	import flash.events.TextEvent;
	import flash.geom.ColorTransform;
	import flash.geom.Matrix;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	public class TextField extends InteractiveObject
	{
		public var antiAliasType:String = "normal";
		public var gridFitType:String = "pixel";
		public var sharpness:Number = 0;
		public var thickness:Number = 0;
		public var embedFonts:Boolean = false;
		public var selectable:Boolean = true;
		public var type:String = "dynamic";
		public var background:Boolean = false;
		public var backgroundColor:uint = 0xFFFFFF;
		public var border:Boolean = false;
		public var borderColor:uint = 0x000000;
		public var maxChars:int = 0;
		public var restrict:String;
		public var displayAsPassword:Boolean = false;
		public var condenseWhite:Boolean = false;
		public var mouseWheelEnabled:Boolean = true;
		public var alwaysShowSelection:Boolean = false;
		public var useRichTextClipboard:Boolean = false;
		public var styleSheet:Object;
		public var scrollH:int = 0;

		private var _text:String = "";
		private var _format:TextFormat;
		private var _default:TextFormat;
		// _format is a copy of _default not changed since: setting the text needs no new copy (a game
		// sets a text every frame: 15 578 copies of the same format in a Snailiad replay; audit, 2026-11-26)
		private var _formatIsDefault:Boolean = true;
		private var _autoSize:String = "none";
		private var _wordWrap:Boolean = false;
		private var _multiline:Boolean = false;
		private var _width:Number = 100;
		private var _height:Number = 100;
		private var _scrollV:int = 1;
		private var _lines:Array;   // [start, length, width] per line, null when the text changed
		private var _selBegin:int = 0; // the selection: from caret to anchor (input text)
		private var _selEnd:int = 0;
		private var _anchor:int = 0;   // where the mouse went down: a drag selects from there
		private var _dragging:Boolean = false;

		public function TextField()
		{
			super();
			_default = new TextFormat("Times New Roman", 12, 0, false, false, false, "", "", "left", 0, 0, 0, 0);
			_format = _default.copy();
			// the platform sends a key event to stage.focus when it is set (platform/flash/flash_port.c):
			// an INPUT field that has it edits its text here
			addEventListener(KeyboardEvent.KEY_DOWN, keyDown);
			addEventListener(MouseEvent.MOUSE_DOWN, mouseDown);
			addEventListener(MouseEvent.MOUSE_MOVE, mouseMove);
			addEventListener(MouseEvent.MOUSE_UP, mouseUp);
		}

		// ---- the format ------------------------------------------------------------------------
		public function get defaultTextFormat():TextFormat
		{
			return _default.copy();
		}

		public function set defaultTextFormat(f:TextFormat):void
		{
			_default = _default.copy();
			_default.mergeFrom(f);
			if (_text.length == 0) {
				_format = _default.copy();
				_formatIsDefault = true;
			} else
				_formatIsDefault = false; /* _format is a copy of the default before */
		}

		public function setTextFormat(format:TextFormat, beginIndex:int = -1, endIndex:int = -1):void
		{
			var font:String = fontName(), size:int = fontSize();
			var spacing:Object = _format.letterSpacing;
			_format.mergeFrom(format);
			_formatIsDefault = false;
			// the lines depend on the font, its size and the letter spacing only (layout, widthOf): an alignment or a
			// colour keeps them. Flixel 2.5's FlxText.calcFrame sets the format 2-4 times a draw (a centred line drawn
			// left aligned, its shadow colour, back): each laid the text out again (Kingdom, 2026-11-27)
			if (fontName() != font || fontSize() != size || _format.letterSpacing != spacing)
				_lines = null;
			autoSizeNow();
		}

		public function getTextFormat(beginIndex:int = -1, endIndex:int = -1):TextFormat
		{
			return _format.copy();
		}

		private function fontName():String
		{
			return _format.font;
		}

		private function fontSize():int
		{
			return _format.size == null ? 12 : int(_format.size);
		}

		// ---- text --------------------------------------------------------------------------------
		public function get text():String
		{
			return _text;
		}

		public function set text(value:String):void
		{
			if (value == null)
				throw new TypeError("Error #2007: Parameter text must be non-null.", 2007);
			var cr:String = toCR(value);
			// the same text in the default format: nothing changes, the lines stay laid out. Flixel's FlxText and
			// the games set their text every frame; each set laid it out again, character by character (Kingdom:
			// ~10% of the 3DS's time in TextField.widthOf / TextRender.advance, azahar_profile.py 2026-11-27)
			if (cr == _text && _formatIsDefault && _lines != null)
				return;
			_text = cr;
			_scrollV = 1; /* a new text starts at its top (an old scroll position showed nothing) */
			scrollH = 0;
			_selBegin = _selEnd = cr.length;
			if (!_formatIsDefault) {
				_format = _default.copy();
				_formatIsDefault = true;
			}
			_lines = null;
			autoSizeNow();
		}

		public function appendText(newText:String):void
		{
			_text += toCR(newText);
			_selBegin = _selEnd = _text.length;
			_lines = null;
			autoSizeNow();
		}

		// line ends as "\r" (Flash keeps them so). A text with no "\n" has nothing to change: it is not
		// split and joined twice (most texts a game sets each frame; audit SINIR_METIN_SES, 2026-11-26)
		private static function toCR(s:String):String
		{
			if (s.indexOf("\n") < 0)
				return s;
			return s.split("\r\n").join("\r").split("\n").join("\r");
		}

		/* Flash Player's (undocumented) paste of rich text: the text without its markup */
		public function insertXMLText(beginIndex:int, endIndex:int, richText:String, pasting:Boolean = false):void
		{
			replaceText(beginIndex, endIndex, richText.replace(/<[^>]*>/g, ""));
		}

		public function replaceText(beginIndex:int, endIndex:int, newText:String):void
		{
			_text = _text.substring(0, beginIndex) + newText + _text.substring(endIndex);
			_scrollV = 1;
			scrollH = 0;
			_selBegin = _selEnd = _text.length;
			_lines = null;
			autoSizeNow();
		}

		// as Flash: each line a paragraph, so that what a game adds after it starts a new line (htmlText +=).
		// ADAPTATION: no TEXTFORMAT and FONT markup around them (the setter reads no formats); a field with one
		// line gives its text as it is.
		public function get htmlText():String
		{
			if (!multiline || _text.length == 0)
				return _text;
			var align:String = _format.align == null ? "LEFT" : String(_format.align).toUpperCase();
			var lines:Array = _text.split("\r");
			var out:String = "";
			for (var i:int = 0; i < lines.length; i++) {
				var line:String = String(lines[i]).split("&").join("&amp;").split("<").join("&lt;").split(">").join("&gt;");
				out += "<P ALIGN=\"" + align + "\">" + line + "</P>";
			}
			return out;
		}

		// the text of the HTML without its tags; <br> and </p> end a line; the usual entities. The tags open at the
		// first character (<font color size face letterspacing>, <b>, <i>, <u>, <p align>, <a href target>,
		// <textformat leading leftmargin rightmargin indent blockindent>) set the field's format over the default
		// (TEXTFIELD_AUDIT Y3). ADAPTATION: one format for the whole text, so it is the first character's, as
		// getTextFormat(0, 1) gives in Flash; a later tag changes nothing.
		public function set htmlText(value:String):void
		{
			var out:String = "";
			var i:int = 0;
			var cur:TextFormat = new TextFormat();
			var open:Array = [];
			var first:TextFormat = null;
			while (i < value.length) {
				var ch:String = value.charAt(i);
				if (first == null && ch != "<")
					first = cur.copy(); /* the first character (an entity too) */
				if (ch == "<") {
					var end:int = value.indexOf(">", i);
					if (end < 0)
						break;
					var raw:String = value.substring(i + 1, end);
					var tag:String = raw.toLowerCase();
					if (tag == "br" || tag == "br/" || tag == "br /" || tag == "/p" ||
						tag == "sbr" || tag == "sbr/" || tag == "sbr /") {
						if (first == null)
							first = cur.copy();
						out += "\r";
					} else if (first == null)
						cur = htmlTag(raw, tag, cur, open);
					i = end + 1;
				} else if (ch == "&") {
					var semi:int = value.indexOf(";", i);
					var ent:String = semi > i ? value.substring(i + 1, semi) : "";
					var rep:String = ent == "lt" ? "<" : ent == "gt" ? ">" : ent == "amp" ? "&" : ent == "quot" ? "\"" : ent == "apos" ? "'" : ent == "nbsp" ? " " : null;
					if (rep != null) {
						out += rep;
						i = semi + 1;
					} else {
						out += ch;
						i++;
					}
				} else {
					out += ch;
					i++;
				}
			}
			if (out.length > 0 && out.charAt(out.length - 1) == "\r")
				out = out.substring(0, out.length - 1);
			var tags:TextFormat = first != null ? first : cur;
			// the same text in the same format: nothing changes (a game sets htmlText every frame, as text)
			var target:TextFormat = _default.copy();
			target.mergeFrom(tags);
			if (toCR(out) == _text && _lines != null && sameFormat(target, _format))
				return;
			text = out;
			// only when it changes the format: a field that keeps its default format keeps text's shortcut for a
			// text set again (the getter's <P ALIGN="LEFT"> comes back)
			var merged:TextFormat = _format.copy();
			merged.mergeFrom(tags);
			if (!sameFormat(merged, _format))
				setTextFormat(tags);
		}

		private static function sameFormat(a:TextFormat, b:TextFormat):Boolean
		{
			return a.font == b.font && a.size == b.size && a.color == b.color && a.bold == b.bold &&
				a.italic == b.italic && a.underline == b.underline && a.url == b.url && a.target == b.target &&
				a.align == b.align && a.leftMargin == b.leftMargin && a.rightMargin == b.rightMargin &&
				a.indent == b.indent && a.leading == b.leading && a.letterSpacing == b.letterSpacing &&
				a.blockIndent == b.blockIndent;
		}

		// one tag of htmlText before the first character: an opening tag sets its attributes on a copy of the
		// format (the old one kept on open), its closing tag takes the old one back
		private function htmlTag(raw:String, tag:String, cur:TextFormat, open:Array):TextFormat
		{
			var closing:Boolean = tag.charAt(0) == "/";
			var name:String = (closing ? tag.substring(1) : tag).split(" ")[0].split("/")[0];
			var known:Boolean = name == "font" || name == "b" || name == "i" || name == "u" || name == "p" ||
				name == "a" || name == "textformat";
			if (!known)
				return cur;
			if (closing)
				return open.length > 0 ? TextFormat(open.pop()) : cur;
			if (tag.charAt(tag.length - 1) == "/")
				return cur; /* <b/>: opens and closes at once */
			open.push(cur);
			var f:TextFormat = cur.copy();
			if (name == "b")
				f.bold = true;
			else if (name == "i")
				f.italic = true;
			else if (name == "u")
				f.underline = true;
			var v:String;
			if (name == "font") {
				v = htmlAttr(raw, tag, "color");
				if (v != null && v.charAt(0) == "#")
					f.color = uint(parseInt(v.substring(1), 16));
				v = htmlAttr(raw, tag, "size");
				if (v != null) {
					var base:int = f.size != null ? int(f.size) : _default.size != null ? int(_default.size) : 12;
					var n:int = parseInt(v.charAt(0) == "+" ? v.substring(1) : v);
					f.size = v.charAt(0) == "+" || v.charAt(0) == "-" ? base + n : n;
				}
				v = htmlAttr(raw, tag, "face");
				if (v != null)
					f.font = v;
				v = htmlAttr(raw, tag, "letterspacing");
				if (v != null)
					f.letterSpacing = Number(v);
			} else if (name == "p") {
				v = htmlAttr(raw, tag, "align");
				if (v != null)
					f.align = v.toLowerCase();
			} else if (name == "a") {
				v = htmlAttr(raw, tag, "href");
				if (v != null)
					f.url = v;
				v = htmlAttr(raw, tag, "target");
				if (v != null)
					f.target = v;
			} else if (name == "textformat") {
				v = htmlAttr(raw, tag, "leading");
				if (v != null && v != "")
					f.leading = int(v);
				v = htmlAttr(raw, tag, "leftmargin");
				if (v != null && v != "")
					f.leftMargin = int(v);
				v = htmlAttr(raw, tag, "rightmargin");
				if (v != null && v != "")
					f.rightMargin = int(v);
				v = htmlAttr(raw, tag, "indent");
				if (v != null && v != "")
					f.indent = int(v);
				v = htmlAttr(raw, tag, "blockindent");
				if (v != null && v != "")
					f.blockIndent = int(v);
			}
			return f;
		}

		// the value of an attribute of a tag (name="v", name='v' or name=v), its case kept; null when there is none
		private static function htmlAttr(raw:String, tag:String, name:String):String
		{
			var at:int = tag.indexOf(" " + name + "=");
			if (at < 0)
				return null;
			var p:int = at + name.length + 2;
			var q:String = raw.charAt(p);
			if (q == "\"" || q == "'") {
				var close:int = raw.indexOf(q, p + 1);
				return close < 0 ? raw.substring(p + 1) : raw.substring(p + 1, close);
			}
			var stop:int = raw.indexOf(" ", p);
			return stop < 0 ? raw.substring(p) : raw.substring(p, stop);
		}

		public function get length():int
		{
			return _text.length;
		}

		public function get textColor():uint
		{
			return _format.color == null ? 0 : uint(_format.color);
		}

		public function set textColor(value:uint):void
		{
			_format.color = value;
			_formatIsDefault = false;
		}

		// ---- size --------------------------------------------------------------------------------
		public function get autoSize():String
		{
			return _autoSize;
		}

		public function set autoSize(value:String):void
		{
			if (value != "none" && value != "left" && value != "center" && value != "right")
				throw new ArgumentError("Error #2008: Parameter autoSize must be one of the accepted values.", 2008);
			_autoSize = value;
			autoSizeNow();
		}

		public function get wordWrap():Boolean
		{
			return _wordWrap;
		}

		public function set wordWrap(value:Boolean):void
		{
			_wordWrap = value;
			_lines = null;
			autoSizeNow();
		}

		public function get multiline():Boolean
		{
			return _multiline;
		}

		public function set multiline(value:Boolean):void
		{
			_multiline = value;
		}

		override public function get width():Number
		{
			return _width * scaleX;
		}

		override public function set width(value:Number):void
		{
			_width = Math.max(0, value);
			_lines = null;
			autoSizeNow();
		}

		override public function get height():Number
		{
			return _height * scaleY;
		}

		override public function set height(value:Number):void
		{
			_height = Math.max(0, value);
		}

		override public function contentRect():Array
		{
			return [0, 0, _width, _height];
		}

		// contentRect without its Array (bounds are asked every frame; audit SINIR_METIN_SES, 2026-11-26)
		override public function contentBox():Boolean
		{
			boxL = 0;
			boxT = 0;
			boxR = _width;
			boxB = _height;
			return true;
		}

		private function autoSizeNow():void
		{
			if (_autoSize == "none")
				return;
			var w:Number = textWidth + 4;
			var h:Number = textHeight + 4;
			if (!_wordWrap) {
				if (_autoSize == "center")
					x += (_width - w) / 2;
				else if (_autoSize == "right")
					x += _width - w;
				_width = w;
			}
			_height = h;
		}

		// ---- layout ------------------------------------------------------------------------------
		private function widthOf(s:String):int
		{
			var f:String = fontName();
			var size:int = fontSize();
			var spacing:int = _format.letterSpacing == null ? 0 : int(_format.letterSpacing);
			// the font's advances over the UTF-8 text (a code point may take more than one byte)
			return TextRender.advanceText(f, size, s) + spacing * s.length;
		}

		private function layout():Array
		{
			if (_lines != null)
				return _lines;
			_lines = [];
			var maxW:Number = _width - 4;
			var paragraphs:Array = _text.split("\r");
			var start:int = 0;
			for (var p:int = 0; p < paragraphs.length; p++) {
				var para:String = paragraphs[p];
				if (!_wordWrap || widthOf(para) <= maxW) {
					_lines.push([start, para.length, widthOf(para)]);
				} else {
					// whole words while they fit; a word longer than the line is broken by characters
					var from:int = 0;
					while (from < para.length) {
						var best:int = -1;
						for (var i:int = from + 1; i <= para.length; i++) {
							if (i == para.length || para.charAt(i) == " ") {
								if (widthOf(para.substring(from, i)) <= maxW)
									best = i;
								else
									break;
							}
						}
						if (best < 0) {
							best = from + 1;
							while (best < para.length && widthOf(para.substring(from, best + 1)) <= maxW)
								best++;
						}
						var line:String = para.substring(from, best);
						_lines.push([start + from, line.length, widthOf(line)]);
						from = best;
						while (from < para.length && para.charAt(from) == " ")
							from++;
					}
				}
				start += para.length + 1;
			}
			return _lines;
		}

		private function lineHeight():int
		{
			var leading:int = _format.leading == null ? 0 : int(_format.leading);
			return TextRender.lineHeight(fontName(), fontSize()) + leading;
		}

		public function get numLines():int
		{
			return layout().length;
		}

		public function get textWidth():Number
		{
			var w:Number = 0;
			var lines:Array = layout();
			for (var i:int = 0; i < lines.length; i++)
				w = Math.max(w, lines[i][2]);
			return w;
		}

		public function get textHeight():Number
		{
			var lines:Array = layout();
			if (_text.length == 0)
				return 0;
			return lines.length * lineHeight();
		}

		public function getLineMetrics(lineIndex:int):TextLineMetrics
		{
			var lines:Array = layout();
			if (lineIndex < 0 || lineIndex >= lines.length)
				throw new RangeError("Error #2006: The supplied index is out of bounds.", 2006);
			var asc:Number = TextRender.ascent(fontName(), fontSize());
			var desc:Number = TextRender.descent(fontName(), fontSize());
			var leading:Number = _format.leading == null ? 0 : Number(_format.leading);
			return new TextLineMetrics(lineX(lines[lineIndex][2]), lines[lineIndex][2], asc + desc + leading, asc, desc, leading);
		}

		public function getLineText(lineIndex:int):String
		{
			var lines:Array = layout();
			if (lineIndex < 0 || lineIndex >= lines.length)
				throw new RangeError("Error #2006: The supplied index is out of bounds.", 2006);
			return _text.substr(lines[lineIndex][0], lines[lineIndex][1]);
		}

		public function getLineLength(lineIndex:int):int
		{
			return getLineText(lineIndex).length;
		}

		public function getLineOffset(lineIndex:int):int
		{
			var lines:Array = layout();
			if (lineIndex < 0 || lineIndex >= lines.length)
				throw new RangeError("Error #2006: The supplied index is out of bounds.", 2006);
			return lines[lineIndex][0];
		}

		public function getLineIndexOfChar(charIndex:int):int
		{
			var lines:Array = layout();
			for (var i:int = lines.length - 1; i >= 0; i--)
				if (charIndex >= lines[i][0])
					return i;
			return -1;
		}

		public function get scrollV():int
		{
			return _scrollV;
		}

		public function set scrollV(value:int):void
		{
			_scrollV = Math.max(1, Math.min(value, maxScrollV));
		}

		public function get maxScrollV():int
		{
			var visible:int = Math.max(1, int((_height - 4) / Math.max(1, lineHeight())));
			return Math.max(1, numLines - visible + 1);
		}

		public function get bottomScrollV():int
		{
			var visible:int = Math.max(1, int((_height - 4) / Math.max(1, lineHeight())));
			return Math.min(numLines, _scrollV + visible - 1);
		}

		public function get maxScrollH():int
		{
			return Math.max(0, int(textWidth + 4 - _width));
		}

		public function setSelection(beginIndex:int, endIndex:int):void
		{
			var n:int = _text.length;
			_selBegin = beginIndex < 0 ? 0 : beginIndex > n ? n : beginIndex;
			_selEnd = endIndex < 0 ? 0 : endIndex > n ? n : endIndex;
			ensureCaretVisible();
		}

		public function get selectionBeginIndex():int { return _selBegin < _selEnd ? _selBegin : _selEnd; }
		public function get selectionEndIndex():int { return _selBegin < _selEnd ? _selEnd : _selBegin; }
		public function get caretIndex():int { return _selEnd; }

		// ---- input (type INPUT, with the stage's focus) ------------------------------------------
		// the platform sends a key event to stage.focus (platform/flash/flash_port.c key_event)
		private function keyDown(e:KeyboardEvent):void
		{
			if (type != TextFieldType.INPUT || stage == null || stage.focus != this)
				return;
			var code:int = int(e.keyCode);
			if (code == 8) { // BACKSPACE
				edited(true);
				return;
			}
			if (code == 46) { // DELETE
				edited(false);
				return;
			}
			if (code == 37) { // LEFT
				moveCaret(-1);
				return;
			}
			if (code == 39) { // RIGHT
				moveCaret(1);
				return;
			}
			if (code == 38 || code == 40) { // UP / DOWN: the same x on the line above/below
				if (!_multiline)
					return;
				var pt:Point = caretPoint();
				_selBegin = _selEnd = indexAt(pt.x, pt.y + (code == 38 ? -lineHeight() : lineHeight()));
				ensureCaretVisible();
				return;
			}
			if (code == 36) { // HOME: the line's start (the whole text when not multiline)
				_selBegin = _selEnd = _multiline ? lineOf(selectionEndIndex)[0] : 0;
				ensureCaretVisible();
				return;
			}
			if (code == 35) { // END: the line's end
				if (_multiline) {
					var last:Array = lineOf(selectionEndIndex);
					_selBegin = _selEnd = last[0] + last[1];
				} else {
					_selBegin = _selEnd = _text.length;
				}
				ensureCaretVisible();
				return;
			}
			if (code == 13 && !_multiline)
				return;
			if (e.charCode == 0)
				return;
			insert(String.fromCharCode(e.charCode));
		}

		// the layout line a character index is on (the \r at a line's end counts as that line)
		private function lineOf(index:int):Array
		{
			var lines:Array = layout();
			if (lines.length == 0)
				return [0, 0, 0];
			for (var i:int = 0; i < lines.length; i++)
				if (index < lines[i][0] + lines[i][1] + 1)
					return lines[i];
			return lines[lines.length - 1];
		}

		// the caret's line in view: scrollV follows it (as Flash does while typing or moving)
		private function ensureCaretVisible():void
		{
			var lines:Array = layout();
			var line:Array = lineOf(selectionEndIndex);
			var row:int = 0;
			for (var i:int = 0; i < lines.length; i++)
				if (lines[i] == line) {
					row = i;
					break;
				}
			var visible:int = Math.max(1, int((_height - 4) / Math.max(1, lineHeight())));
			if (row < _scrollV - 1)
				scrollV = row + 1;
			else if (row >= _scrollV - 1 + visible)
				scrollV = row - visible + 2;
			// the same sideways: the caret stays inside the field's width
			var caretX:Number = widthOf(_text.substr(line[0], selectionEndIndex - line[0]));
			var w:int = int(_width) - 4;
			if (caretX < scrollH)
				scrollH = int(caretX);
			else if (w > 0 && caretX > scrollH + w)
				scrollH = int(caretX - w);
		}

		// the caret's place in the field (x: the line's left edge plus its text before the caret)
		private function caretPoint():Point
		{
			var lines:Array = layout();
			var line:Array = lineOf(selectionEndIndex);
			var row:int = 0;
			for (var i:int = 0; i < lines.length; i++)
				if (lines[i] == line) {
					row = i;
					break;
				}
			var prefix:String = _text.substr(line[0], selectionEndIndex - line[0]);
			return new Point(lineX(line[2]) + widthOf(prefix), 2 + row * lineHeight() + lineHeight() / 2);
		}

		// the character place nearest to a point of the field (the caret after a click)
		private function indexAt(x:Number, y:Number):int
		{
			var lines:Array = layout();
			if (lines.length == 0)
				return 0;
			var lh:int = lineHeight();
			var row:int = lh > 0 ? int((y - 2) / lh) : 0;
			row = row < 0 ? 0 : row >= lines.length ? lines.length - 1 : row;
			var start:int = lines[row][0], len:int = lines[row][1];
			var w:Number = lineX(lines[row][2]);
			var f:String = fontName(), size:int = fontSize();
			var spacing:int = _format.letterSpacing == null ? 0 : int(_format.letterSpacing);
			for (var k:int = 0; k < len; k++) {
				var a:int = TextRender.advance(f, size, _text.charCodeAt(start + k)) + spacing;
				if (x < w + a / 2)
					break;
				w += a;
			}
			return start + k;
		}

		private function mouseDown(e:MouseEvent):void
		{
			if (stage == null)
				return;
			if (type == TextFieldType.INPUT)
				stage.focus = this; // as Flash: a click on an input field focuses it
			if (selectable || type == TextFieldType.INPUT) {
				_selBegin = _selEnd = _anchor = indexAt(e.localX, e.localY);
				_dragging = true;
				ensureCaretVisible();
			} else {
				_dragging = false;
			}
			if (type == TextFieldType.INPUT)
				requestKeyboard(); // after the caret: the text goes in where it was clicked
		}

		private function mouseMove(e:MouseEvent):void
		{
			if (!_dragging || !e.buttonDown)
				return;
			_selBegin = _anchor;
			_selEnd = indexAt(e.localX, e.localY);
			ensureCaretVisible();
		}

		private function mouseUp(e:MouseEvent):void
		{
			_dragging = false;
		}

		// the console's on-screen keyboard (SoftKeyboard, the platform): what it gives is typed in,
		// so maxChars and restrict are applied as for a key
		public function requestKeyboard():void
		{
			if (type != TextFieldType.INPUT)
				return;
			var got:String = SoftKeyboard.ask(_text, maxChars, restrict);
			if (got == null)
				return;
			for (var i:int = 0; i < got.length; i++)
				insert(got.charAt(i));
		}

		// removes the selection, or one character beside the caret (back: before it)
		private function edited(back:Boolean):void
		{
			var b:int = selectionBeginIndex, e:int = selectionEndIndex;
			if (b == e) {
				if (back) {
					if (b == 0)
						return;
					b--;
				} else {
					if (e >= _text.length)
						return;
					e++;
				}
			}
			_text = _text.substring(0, b) + _text.substring(e);
			_selBegin = _selEnd = b;
			_lines = null;
			autoSizeNow();
			ensureCaretVisible();
			dispatchEvent(new Event(Event.CHANGE));
		}

		private function moveCaret(by:int):void
		{
			var c:int = by < 0 ? selectionBeginIndex : selectionEndIndex;
			c += by;
			c = c < 0 ? 0 : c > _text.length ? _text.length : c;
			_selBegin = _selEnd = c;
			ensureCaretVisible();
		}

		private function insert(ch:String):void
		{
			var b:int = selectionBeginIndex, e:int = selectionEndIndex;
			if (maxChars > 0) {
				var room:int = maxChars - (_text.length - (e - b));
				if (room <= 0)
					return;
				if (ch.length > room)
					ch = ch.substring(0, room);
			}
			if (!allowed(ch))
				return;
			// TEXT_INPUT first: a listener may prevent it (preventDefault)
			if (!dispatchEvent(new TextEvent(TextEvent.TEXT_INPUT, false, true, ch)))
				return;
			_text = _text.substring(0, b) + ch + _text.substring(e);
			_selBegin = _selEnd = b + ch.length;
			_lines = null;
			autoSizeNow();
			ensureCaretVisible();
			dispatchEvent(new Event(Event.CHANGE));
		}

		// restrict: the characters allowed, ranges "a-z"; ^ first: all but them; \ escapes
		private function allowed(s:String):Boolean
		{
			if (restrict == null || restrict.length == 0)
				return true;
			var pat:String = restrict;
			var negate:Boolean = pat.charAt(0) == "^";
			if (negate)
				pat = pat.substring(1);
			for (var i:int = 0; i < s.length; i++) {
				if (allowedOne(s.charAt(i), pat) == negate)
					return false;
			}
			return true;
		}

		private static function allowedOne(ch:String, pat:String):Boolean
		{
			for (var k:int = 0; k < pat.length; k++) {
				var c:String = pat.charAt(k);
				if (c == "\\" && k + 1 < pat.length) {
					k++;
					if (pat.charAt(k) == ch)
						return true;
				} else if (k + 2 < pat.length && pat.charAt(k + 1) == "-") {
					if (ch >= c && ch <= pat.charAt(k + 2))
						return true;
					k += 2;
				} else if (c == ch) {
					return true;
				}
			}
			return false;
		}

		private function lineX(lineWidth:Number):Number
		{
			var align:String = _format.align;
			if (align == "center")
				return 2 + Math.floor((_width - 4 - lineWidth) / 2);
			if (align == "right" || align == "end")
				return _width - 2 - lineWidth;
			return 2;
		}

		// ---- drawing -----------------------------------------------------------------------------
		override public function pixelContent():Boolean
		{
			return true;
		}

		override public function renderContent(target:BitmapData, m:Matrix, ct:ColorTransform):void
		{
			if (background)
				fillBox(target, m, ct, 0, 0, _width, _height, backgroundColor);
			if (border) {
				fillBox(target, m, ct, 0, 0, _width, 1, borderColor);
				fillBox(target, m, ct, 0, _height - 1, _width, 1, borderColor);
				fillBox(target, m, ct, 0, 0, 1, _height, borderColor);
				fillBox(target, m, ct, _width - 1, 0, 1, _height, borderColor);
			}
			var rm:Number = ct != null ? ct.redMultiplier : 1;
			var gm:Number = ct != null ? ct.greenMultiplier : 1;
			var bm:Number = ct != null ? ct.blueMultiplier : 1;
			var am:Number = ct != null ? ct.alphaMultiplier : 1;
			var ro:Number = ct != null ? ct.redOffset : 0;
			var go:Number = ct != null ? ct.greenOffset : 0;
			var bo:Number = ct != null ? ct.blueOffset : 0;
			var ao:Number = ct != null ? ct.alphaOffset : 0;
			var lines:Array = layout();
			var lh:int = lineHeight();
			var color:uint = textColor;
			for (var i:int = _scrollV - 1; i < lines.length; i++) {
				var y:Number = 2 + (i - (_scrollV - 1)) * lh;
				if (y > _height)
					break;
				var s:String = _text.substr(lines[i][0], lines[i][1]);
				if (displayAsPassword)
					s = new Array(s.length + 1).join("*");
				TextRender.drawText(target, fontName(), fontSize(), s, lineX(lines[i][2]) - scrollH, y, color,
					m.a, m.b, m.c, m.d, m.tx, m.ty, rm, gm, bm, am, ro, go, bo, ao);
			}
		}

		// an axis-aligned box of the field (background, border) into the target
		private static function fillBox(target:BitmapData, m:Matrix, ct:ColorTransform, x:Number, y:Number, w:Number, h:Number, color:uint):void
		{
			var x0:Number = m.a * x + m.c * y + m.tx;
			var y0:Number = m.b * x + m.d * y + m.ty;
			var x1:Number = m.a * (x + w) + m.c * (y + h) + m.tx;
			var y1:Number = m.b * (x + w) + m.d * (y + h) + m.ty;
			var rm:Number = ct != null ? ct.redMultiplier : 1;
			var gm:Number = ct != null ? ct.greenMultiplier : 1;
			var bm:Number = ct != null ? ct.blueMultiplier : 1;
			var am:Number = ct != null ? ct.alphaMultiplier : 1;
			var ro:Number = ct != null ? ct.redOffset : 0;
			var go:Number = ct != null ? ct.greenOffset : 0;
			var bo:Number = ct != null ? ct.blueOffset : 0;
			var ao:Number = ct != null ? ct.alphaOffset : 0;
			var r:int = Math.max(0, Math.min(255, ((color >> 16) & 255) * rm + ro));
			var g:int = Math.max(0, Math.min(255, ((color >> 8) & 255) * gm + go));
			var b:int = Math.max(0, Math.min(255, (color & 255) * bm + bo));
			var a:int = Math.max(0, Math.min(255, 255 * am + ao));
			if (a == 0)
				return;
			var left:int = Math.round(Math.min(x0, x1));
			var top:int = Math.round(Math.min(y0, y1));
			var right:int = Math.round(Math.max(x0, x1));
			var bottom:int = Math.round(Math.max(y0, y1));
			var argb:uint = (uint(a) << 24) | (r << 16) | (g << 8) | b;
			if (a == 255) {
				target.fillRect(new Rectangle(left, top, right - left, bottom - top), argb);
				return;
			}
			for (var py:int = top; py < bottom; py++)
				for (var px:int = left; px < right; px++)
					target.setPixel32(px, py, blend(argb, target.getPixel32(px, py)));
		}

		private static function blend(src:uint, dst:uint):uint
		{
			var sa:Number = (src >>> 24) / 255;
			var da:Number = (dst >>> 24) / 255;
			var oa:Number = sa + da * (1 - sa);
			if (oa <= 0)
				return 0;
			var r:int = Math.round((((src >> 16) & 255) * sa + ((dst >> 16) & 255) * da * (1 - sa)) / oa);
			var g:int = Math.round((((src >> 8) & 255) * sa + ((dst >> 8) & 255) * da * (1 - sa)) / oa);
			var b:int = Math.round(((src & 255) * sa + (dst & 255) * da * (1 - sa)) / oa);
			return (uint(Math.round(oa * 255)) << 24) | (r << 16) | (g << 8) | b;
		}
	}
}
