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
//   over a range, of those characters only (one character with beginIndex alone);
//   defaultTextFormat is used for text set later;
// * htmlText's tags give each part of the text its own format; getTextFormat over a range keeps
//   the properties its characters share and leaves the others null;
// * a line is as high as its highest part; the parts of a line sit on one baseline.
// ADAPTATION: bold / italic / underline are not drawn differently; only ASCII glyphs are drawn;
// paragraph properties (align) are read from a line's first character, not set per paragraph;
// an input field's caret moves up and down by the first format's line height.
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

		private var _text:String = "";
		private var _sheet:StyleSheet;
		private var _html:String; // the htmlText the text was made from, null when it was set in another way
		private var _read:HtmlRead; // the HTML the text and its formats are exactly from; null once either changed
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
		private var _scrollH:int = 0;
		private var _lines:Array;   // [start, length, width] per line, null when the text changed; with
		                            // _runs also [height, ascent, descent, leading]
		// the parts of the text with their own format: null when _format is the whole text's; else
		// [begin, TextFormat] by begin, the first at 0, each up to the next. _format is then the first part's.
		private var _runs:Array;
		private var _selBegin:int = 0; // the selection: from caret to anchor (input text)
		private var _selEnd:int = 0;
		private var _anchor:int = 0;   // where the mouse went down: a drag selects from there
		private var _dragging:Boolean = false;

		public function TextField()
		{
			super();
			_default = new TextFormat("Times New Roman", 12, 0, false, false, false, "", "", "left", 0, 0, 0, 0);
			_default.blockIndent = 0;
			_default.letterSpacing = 0;
			_default.kerning = false;
			_default.bullet = false;
			_format = _default.copy();
			// the platform sends a key event to stage.focus when it is set (platform/flash/flash_port.c):
			// an INPUT field that has it edits its text here
			addEventListener(KeyboardEvent.KEY_DOWN, keyDown);
			addEventListener(MouseEvent.MOUSE_DOWN, mouseDown);
			addEventListener(MouseEvent.MOUSE_MOVE, mouseMove);
			addEventListener(MouseEvent.MOUSE_UP, mouseUp);
		}

		// the four listeners above are in every field: they do something in one that takes text (EventDispatcher.nativeHears)
		private static const OWN:Array = ["keyDown", "mouseDown", "mouseMove", "mouseUp"];

		override public function nativeHears(own:Array = null):String
		{
			return type == "input" ? "text" : super.nativeHears(OWN);
		}

		// SwfTimeline.textField: this new field is as `t`, one of the same character that nobody else has: the text is not
		// read as HTML and laid out again each time a clip comes back to its frame (Big Pixel Racing's looping clips:
		// 16% of its game code, 2026-12-22)
		public function startAs(t:TextField):void
		{
			embedFonts = t.embedFonts;
			selectable = t.selectable;
			displayAsPassword = t.displayAsPassword;
			border = t.border;
			_multiline = t._multiline;
			_wordWrap = t._wordWrap;
			_width = t._width;
			_height = t._height;
			x = t.x;
			y = t.y;
			_read = null;
			_text = t._text;
			_selBegin = _selEnd = t._selEnd;
			_default = t._default.copy();
			_formatIsDefault = t._formatIsDefault;
			_runs = null;
			if (t._runs == null) {
				_format = t._format.copy();
			} else {
				_runs = [];
				for (var r:int = 0; r < t._runs.length; r++)
					_runs.push([t._runs[r][0], TextFormat(t._runs[r][1]).copy()]);
				_format = TextFormat(_runs[0][1]);
			}
			_lines = t.layout(); // (never written after it is made)
		}

		// ---- the format ------------------------------------------------------------------------
		public function get defaultTextFormat():TextFormat
		{
			return _default.copy();
		}

		public function set defaultTextFormat(f:TextFormat):void
		{
			noSheet();
			if (f == null) // Flash's #2007, not a #1009 from mergeFrom (audit NK3)
				throw new TypeError("Error #2007: Parameter format must be non-null.", 2007);
			_default = _default.copy();
			_default.mergeFrom(f);
			_read = null;
			if (_text.length == 0) {
				_format = _default.copy();
				_formatIsDefault = true;
			} else
				_formatIsDefault = false; /* _format is a copy of the default before */
		}

		public function setTextFormat(format:TextFormat, beginIndex:int = -1, endIndex:int = -1):void
		{
			noSheet();
			this.format(format, beginIndex, endIndex);
		}

		private function format(format:TextFormat, beginIndex:int, endIndex:int):void
		{
			if (format == null)
				throw new TypeError("Error #2007: Parameter format must be non-null.", 2007);
			_read = null;
			var n:int = _text.length;
			if (beginIndex >= 0 && endIndex < 0)
				endIndex = beginIndex + 1; /* as Flash: beginIndex alone is that one character */
			if (beginIndex < 0)
				beginIndex = 0;
			if (endIndex < 0 || endIndex > n)
				endIndex = n;
			if (beginIndex > 0 || endIndex < n) {
				if (beginIndex < endIndex)
					formatRange(format, beginIndex, endIndex);
				return;
			}
			if (_runs != null) {
				for (var r:int = 0; r < _runs.length; r++)
					TextFormat(_runs[r][1]).mergeFrom(format);
				setRuns(_runs);
				_lines = null;
				autoSizeNow();
				return;
			}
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
			if (_text.length == 0)
				return new TextFormat(); // no character has a format: all null (OpenFL's test_getTextFormat, which Adobe AIR runs as well)
			if (_runs == null)
				return _format.copy();
			var n:int = _text.length;
			if (beginIndex >= 0 && endIndex < 0)
				endIndex = beginIndex + 1;
			if (beginIndex < 0)
				beginIndex = 0;
			if (beginIndex > n - 1)
				beginIndex = n - 1;
			if (endIndex < 0 || endIndex > n)
				endIndex = n;
			var r:int = runAt(beginIndex);
			var f:TextFormat = TextFormat(_runs[r][1]).copy();
			for (r++; r < _runs.length && int(_runs[r][0]) < endIndex; r++)
				shared(f, TextFormat(_runs[r][1]));
			return f;
		}

		// the properties of f that g has too; the others null (getTextFormat over parts that differ)
		private static function shared(f:TextFormat, g:TextFormat):void
		{
			if (f.font != g.font)
				f.font = null;
			if (f.size != g.size)
				f.size = null;
			if (f.color != g.color)
				f.color = null;
			if (f.bold != g.bold)
				f.bold = null;
			if (f.italic != g.italic)
				f.italic = null;
			if (f.underline != g.underline)
				f.underline = null;
			if (f.url != g.url)
				f.url = null;
			if (f.target != g.target)
				f.target = null;
			if (f.align != g.align)
				f.align = null;
			if (f.leftMargin != g.leftMargin)
				f.leftMargin = null;
			if (f.rightMargin != g.rightMargin)
				f.rightMargin = null;
			if (f.indent != g.indent)
				f.indent = null;
			if (f.leading != g.leading)
				f.leading = null;
			if (f.letterSpacing != g.letterSpacing)
				f.letterSpacing = null;
			if (f.kerning != g.kerning)
				f.kerning = null;
			if (f.blockIndent != g.blockIndent)
				f.blockIndent = null;
			if (f.bullet != g.bullet)
				f.bullet = null;
		}

		// ---- the parts of the text ----------------------------------------------------------------
		// the part a character is in
		private function runAt(index:int):int
		{
			var r:int = 0;
			while (r + 1 < _runs.length && int(_runs[r + 1][0]) <= index)
				r++;
			return r;
		}

		private function formatAt(index:int):TextFormat
		{
			return _runs == null ? _format : TextFormat(_runs[runAt(index)][1]);
		}

		// where a part ends: the next one's begin, the text's end for the last
		private function runEnd(r:int):int
		{
			return r + 1 < _runs.length ? int(_runs[r + 1][0]) : _text.length;
		}

		// format merged into the characters [b, e) only: the parts are split at b and e
		private function formatRange(format:TextFormat, b:int, e:int):void
		{
			var runs:Array = _runs != null ? _runs : [[0, _format]];
			runs = splitRuns(runs, b);
			runs = splitRuns(runs, e);
			for (var r:int = 0; r < runs.length; r++) {
				var at:int = runs[r][0];
				if (at >= b && at < e) {
					var f:TextFormat = TextFormat(runs[r][1]).copy();
					f.mergeFrom(format);
					runs[r] = [at, f];
				}
			}
			setRuns(runs);
			_lines = null;
			autoSizeNow();
		}

		// the parts with one beginning at index (a copy of the format of the part it was in)
		private static function splitRuns(runs:Array, index:int):Array
		{
			var out:Array = [];
			for (var r:int = 0; r < runs.length; r++) {
				out.push(runs[r]);
				var at:int = runs[r][0];
				if (at < index && (r + 1 >= runs.length || index < int(runs[r + 1][0])))
					out.push([index, TextFormat(runs[r][1]).copy()]);
			}
			return out;
		}

		// the parts after text [b, e) was replaced by n characters: a part that began in it begins after them.
		// The new characters take the format of the first replaced one; typed in (nothing replaced), of the one
		// before them.
		private function spliceRuns(b:int, e:int, n:int):void
		{
			if (_runs == null)
				return;
			var d:int = n - (e - b);
			var runs:Array = [];
			for (var r:int = 0; r < _runs.length; r++) {
				var at:int = _runs[r][0];
				if (at >= e && (at > b || b > 0))
					at += d;
				else if (at > b)
					at = b + n;
				runs.push([at, _runs[r][1]]);
			}
			setRuns(runs);
		}

		// the parts kept: one with no characters left out, two after another in the same format made one. One part
		// left: the whole text's format, _runs null.
		private function setRuns(runs:Array):void
		{
			_read = null;
			var length:int = _text.length;
			var out:Array = [];
			for (var r:int = 0; r < runs.length; r++) {
				var at:int = runs[r][0];
				if (out.length > 0 && at >= length)
					break;
				if (out.length > 0 && int(out[out.length - 1][0]) >= at)
					out.pop(); /* the part before has no characters */
				if (out.length > 0 && sameFormat(TextFormat(out[out.length - 1][1]), TextFormat(runs[r][1])))
					continue;
				out.push([at, runs[r][1]]);
			}
			out[0][0] = 0;
			_format = TextFormat(out[0][1]);
			_runs = out.length > 1 ? out : null;
			_formatIsDefault = false;
		}

		private static function sizeOf(f:TextFormat):int
		{
			return f.size == null ? 12 : int(f.size);
		}

		private static function spacingOf(f:TextFormat):int
		{
			return f.letterSpacing == null ? 0 : int(f.letterSpacing);
		}

		private static function leadingOf(f:TextFormat):int
		{
			return f.leading == null ? 0 : int(f.leading);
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
			_html = null;
			_read = null;
			var cr:String = toCR(value);
			// the same text in the default format: nothing changes, the lines stay laid out. Flixel's FlxText and
			// the games set their text every frame; each set laid it out again, character by character (Kingdom:
			// ~10% of the 3DS's time in TextField.widthOf / TextRender.advance, azahar_profile.py 2026-11-27)
			if (cr == _text && _formatIsDefault && _lines != null)
				return;
			_text = cr;
			_scrollV = 1; /* a new text starts at its top (an old scroll position showed nothing) */
			_scrollH = 0;
			_selBegin = _selEnd = 0; /* the caret at its start (measured on Adobe AIR: OpenFL's TextFieldTest.hx) */
			if (!_formatIsDefault) {
				_format = _default.copy();
				_formatIsDefault = true;
			}
			_runs = null;
			_lines = null;
			autoSizeNow();
		}

		public function appendText(newText:String):void
		{
			_html = null;
			_read = null;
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
			noSheet();
			if (endIndex < beginIndex)
				return; /* (substring gave the part between them twice) */
			newText = toCR(newText);
			_html = null;
			_read = null;
			_text = _text.substring(0, beginIndex) + newText + _text.substring(endIndex);
			spliceRuns(beginIndex, endIndex, newText.length);
			_scrollV = 1;
			_scrollH = 0;
			// the caret after the new text; an input field that has the focus keeps its selection (recorded in Adobe AIR: swf2es)
			if (type != "input" || nativeStage() == null || nativeStage().focus != this) {
				_selBegin = _selEnd = Math.min(Math.max(0, beginIndex) + newText.length, _text.length);
			} else {
				_selBegin = Math.min(_selBegin, _text.length);
				_selEnd = Math.min(_selEnd, _text.length);
			}
			_lines = null;
			autoSizeNow();
		}

		// as Flash: each line a paragraph, so that what a game adds after it starts a new line (htmlText +=).
		// ADAPTATION: no TEXTFORMAT and FONT markup around them when the text has one format; a field with one
		// line gives its text as it is. A text with parts in their own formats gives each part in FONT (B, I, U)
		// markup, so that htmlText += keeps them.
		// With a style sheet it is what was set.
		public function get htmlText():String
		{
			if (_sheet != null && _html != null)
				return _html;
			if (_read == null)
				return toldHtml();
			if (_multiline) {
				if (_read.told == null)
					_read.told = toldHtml();
				return _read.told;
			}
			if (_read.toldLine == null)
				_read.toldLine = toldHtml();
			return _read.toldLine;
		}

		private function toldHtml():String
		{
			if (_runs != null)
				return htmlRuns();
			if (!multiline || _text.length == 0)
				return _text.search(/[&<>]/) < 0 ? _text : TextHtml.escape(_text); /* (htmlText += read its < as a tag) */
			return TextHtml.toHtml(_text, _format.align);
		}

		// the text of the HTML without its tags; <br> and </p> end a line; the usual entities. The tags (<font color
		// size face letterspacing>, <b>, <i>, <u>, <p align>, <a href target>, <textformat leading leftmargin
		// rightmargin indent blockindent>) set the format of the characters inside them over the default
		// (TEXTFIELD_AUDIT Y3; parts in their own formats, #131).
		// With a style sheet a tag's style (its name's, then its class's) is set first, its attributes over it; any tag name
		// can have a style; display "none" leaves out what is in the tag, "block" puts it on lines of its own.
		public function set htmlText(value:String):void
		{
			var was:String = _text, from:int = _selBegin, to:int = _selEnd;
			readHtml(value);
			_html = value;
			if (_text != was) {
				_selBegin = _selEnd = _text.length; /* (here at its end, as Adobe AIR does) */
			} else {
				_selBegin = from; /* the same text again keeps what is selected (recorded in Adobe AIR: swf2es) */
				_selEnd = to;
			}
		}

		public function get styleSheet():StyleSheet { return _sheet; }

		// the text is made again from its HTML with the new styles, or without any (null)
		public function set styleSheet(value:StyleSheet):void
		{
			if (_sheet == value)
				return;
			_sheet = value;
			if (_html != null)
				htmlText = _html;
		}

		private function noSheet():void
		{
			if (_sheet != null)
				throw new Error("Error #2009: This method cannot be used on a text field with a style sheet.", 2009);
		}

		// is a tag open whose style has this display
		private static function displayIn(open:Array, how:String):Boolean
		{
			for (var i:int = 0; i < open.length; i++)
				if (open[i][2] == how)
					return true;
			return false;
		}

		private function readHtml(value:String):void
		{
			// with a style sheet it is read each time (its styles may have changed)
			var read:HtmlRead = _sheet == null ? HtmlRead.find(value, _default) : null;
			if (read == null) {
				read = parsed(value);
				if (_sheet == null)
					read.keep();
			}
			if (read.parts != null)
				htmlParts(read.out, read.parts);
			else
				htmlWhole(read.out, read.tags);
			_read = _sheet == null ? read : null;
		}

		private function parsed(value:String):HtmlRead
		{
			var out:String = "";
			var i:int = 0;
			var cur:TextFormat = new TextFormat();
			var open:Array = [];
			var hidden:Boolean = false;
			var parts:Array = []; /* [begin in out, the tags' format, cur when it began] where the format changes */
			while (i < value.length) {
				var ch:String = value.charAt(i);
				if (ch == "<") {
					var end:int = value.indexOf(">", i);
					if (end < 0)
						break;
					var raw:String = value.substring(i + 1, end);
					var tag:String = raw.toLowerCase();
					if (tag == "br" || tag == "br/" || tag == "br /" || tag == "/p" ||
						tag == "sbr" || tag == "sbr/" || tag == "sbr /") {
						if (!hidden)
							out = htmlChar(out, "\r", cur, parts);
						if (tag == "/p")
							cur = htmlTag(raw, tag, cur, open); /* the paragraph's format ends after its line end */
					} else {
						var was:int = open.length;
						var block:Boolean = was > 0 && open[was - 1][2] == "block";
						cur = htmlTag(raw, tag, cur, open);
						// a block's lines begin and end with it
						if (_sheet != null && !hidden && (open.length > was ? open[was][2] == "block" : open.length < was && block) &&
							out.length > 0 && out.charAt(out.length - 1) != "\r")
							out = htmlChar(out, "\r", cur, parts);
					}
					hidden = _sheet != null && displayIn(open, "none");
					i = end + 1;
				} else if (hidden) {
					i++;
				} else if (ch == "&") {
					var semi:int = value.indexOf(";", i);
					var ent:String = semi > i ? value.substring(i + 1, semi) : "";
					var rep:String = TextHtml.entity(ent);
					if (rep != null) {
						out = htmlChar(out, rep, cur, parts);
						i = semi + 1;
					} else {
						out = htmlChar(out, ch, cur, parts);
						i++;
					}
				} else {
					out = htmlChar(out, ch, cur, parts);
					i++;
				}
			}
			if (out.length > 0 && out.charAt(out.length - 1) == "\r")
				out = out.substring(0, out.length - 1);
			while (parts.length > 1 && int(parts[parts.length - 1][0]) >= out.length)
				parts.pop();
			var read:HtmlRead = new HtmlRead();
			read.value = value;
			read.base = _default;
			read.out = out;
			if (parts.length > 1)
				read.parts = parts;
			else
				read.tags = parts.length == 1 ? TextFormat(parts[0][1]) : cur;
			return read;
		}

		// htmlText in one format: the default one with its tags over it
		private function htmlWhole(out:String, tags:TextFormat):void
		{
			// the same text in the same format: nothing changes (a game sets htmlText every frame, as text)
			var target:TextFormat = _default.copy();
			target.mergeFrom(tags);
			if (_runs == null && out == _text && _lines != null && sameFormat(target, _format))
				return;
			text = out;
			// only when it changes the format: a field that keeps its default format keeps text's shortcut for a
			// text set again (the getter's <P ALIGN="LEFT"> comes back)
			var merged:TextFormat = _format.copy();
			merged.mergeFrom(tags);
			if (!sameFormat(merged, _format))
				format(tags, -1, -1);
		}

		// one character of htmlText's text: a new part when the tags' format changed. Line ends as "\r", as
		// text's setter keeps them ("\r\n" one line end)
		private static function htmlChar(out:String, c:String, cur:TextFormat, parts:Array):String
		{
			if (c == "\n") {
				if (out.length > 0 && out.charAt(out.length - 1) == "\r")
					return out;
				c = "\r";
			}
			if (parts.length == 0 ||
				(parts[parts.length - 1][2] != cur && !sameFormat(TextFormat(parts[parts.length - 1][1]), cur)))
				parts.push([out.length, cur.copy(), cur]);
			return out + c;
		}

		// htmlText with parts in their own formats: each part the default format with its tags over it
		private function htmlParts(out:String, parts:Array):void
		{
			var runs:Array = [];
			for (var p:int = 0; p < parts.length; p++) {
				var f:TextFormat = _default.copy();
				f.mergeFrom(TextFormat(parts[p][1]));
				runs.push([int(parts[p][0]), f]);
			}
			// the same text in the same formats: nothing changes (set every frame, as above)
			if (_runs != null && out == _text && _lines != null && sameRuns(runs))
				return;
			text = out;
			setRuns(runs);
			_lines = null;
			autoSizeNow();
		}

		// runs (as setRuns keeps them) are the text's parts
		private function sameRuns(runs:Array):Boolean
		{
			var k:int = 0;
			for (var r:int = 0; r < runs.length; r++) {
				var f:TextFormat = TextFormat(runs[r][1]);
				if (r > 0 && sameFormat(TextFormat(runs[r - 1][1]), f))
					continue;
				if (k >= _runs.length || int(_runs[k][0]) != int(runs[r][0]) || !sameFormat(TextFormat(_runs[k][1]), f))
					return false;
				k++;
			}
			return k == _runs.length;
		}

		// the text's parts as Flash's htmlText gives them: FONT around each part (B, I, U, A inside), each line a
		// paragraph when multiline
		private function htmlRuns():String
		{
			var out:String = "";
			var start:int = 0;
			var paragraphs:Array = _text.split("\r");
			for (var p:int = 0; p < paragraphs.length; p++) {
				var end:int = start + String(paragraphs[p]).length;
				var body:String = "";
				var from:int = start;
				var r:int = runAt(start);
				while (from < end) {
					var to:int = runEnd(r);
					if (to > end)
						to = end;
					body += htmlPart(_text.substring(from, to), TextFormat(_runs[r][1]));
					from = to;
					r++;
				}
				if (multiline) {
					var align:Object = formatAt(start).align;
					out += "<P ALIGN=\"" + (align == null ? "LEFT" : String(align).toUpperCase()) + "\">" + body + "</P>";
				} else
					out += (p > 0 ? "<BR>" : "") + body;
				start = end + 1;
			}
			return out;
		}

		private static function htmlPart(s:String, f:TextFormat):String
		{
			s = s.split("&").join("&amp;").split("<").join("&lt;").split(">").join("&gt;");
			if (f.underline == true)
				s = "<U>" + s + "</U>";
			if (f.italic == true)
				s = "<I>" + s + "</I>";
			if (f.bold == true)
				s = "<B>" + s + "</B>";
			if (f.url != null && f.url != "")
				s = "<A HREF=\"" + f.url + "\" TARGET=\"" + (f.target == null ? "" : f.target) + "\">" + s + "</A>";
			var c:uint = f.color == null ? 0 : uint(f.color);
			var color:String = c.toString(16).toUpperCase();
			while (color.length < 6)
				color = "0" + color;
			return "<FONT FACE=\"" + f.font + "\" SIZE=\"" + sizeOf(f) + "\" COLOR=\"#" + color + "\" LETTERSPACING=\"" +
				spacingOf(f) + "\" KERNING=\"0\">" + s + "</FONT>";
		}

		private static function sameFormat(a:TextFormat, b:TextFormat):Boolean
		{
			return a.font == b.font && a.size == b.size && a.color == b.color && a.bold == b.bold &&
				a.italic == b.italic && a.underline == b.underline && a.url == b.url && a.target == b.target &&
				a.align == b.align && a.leftMargin == b.leftMargin && a.rightMargin == b.rightMargin &&
				a.indent == b.indent && a.leading == b.leading && a.letterSpacing == b.letterSpacing &&
				a.blockIndent == b.blockIndent;
		}

		// one tag of htmlText: an opening tag sets its attributes on a copy of the
		// format (the old one kept on open), its closing tag takes the old one back
		private function htmlTag(raw:String, tag:String, cur:TextFormat, open:Array):TextFormat
		{
			var closing:Boolean = tag.charAt(0) == "/";
			var name:String = (closing ? tag.substring(1) : tag).split(" ")[0].split("/")[0];
			var known:Boolean = name == "font" || name == "b" || name == "i" || name == "u" || name == "p" ||
				name == "a" || name == "textformat";
			if (!known && (_sheet == null || name.length == 0))
				return cur;
			// a closing tag takes back the format its own opening tag kept; one that closes no open tag changes
			// nothing (a stray </p> no longer ends the <font> around it)
			if (closing) {
				if (open.length > 0 && open[open.length - 1][0] == name)
					return TextFormat(open.pop()[1]);
				return cur;
			}
			if (tag.charAt(tag.length - 1) == "/")
				return cur; /* <b/>: opens and closes at once */
			open.push([name, cur]);
			var f:TextFormat = cur.copy();
			if (_sheet != null) {
				styled(f, name, open);
				if (name == "a")
					styled(f, "a:link", open);
				var kind:String = htmlAttr(raw, tag, "class");
				if (kind != null)
					styled(f, "." + kind, open);
			}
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

		// the style of that name in the style sheet over f; its display is noted on the open tag
		private function styled(f:TextFormat, name:String, open:Array):void
		{
			var style:Object = _sheet.getStyle(name);
			if (style == null)
				return;
			var format:TextFormat = _sheet.transform(style);
			if (format != null)
				f.mergeFrom(format);
			if (style.display != null)
				open[open.length - 1][2] = String(style.display).toLowerCase();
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

		override protected function tabByItself():Boolean { return type == TextFieldType.INPUT; }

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
			// the default format's color too, as Flash (and Ruffle) do: text set later keeps it. tf.textColor = c;
			// tf.text = "..." drew the text black and read textColor back as 0 (audit TEXTFIELD O4)
			_default = _default.copy();
			_read = null;
			_default.color = value;
			_format.color = value;
			_formatIsDefault = false;
			if (_runs != null) {
				for (var r:int = 0; r < _runs.length; r++)
					TextFormat(_runs[r][1]).color = value;
				setRuns(_runs);
			}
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
			return rotation == 0 ? Math.abs(_width * scaleX) : super.width; // (turned: its box on the parent, T_TextTurnedSize)
		}

		override public function set width(value:Number):void
		{
			_width = Math.max(0, value);
			_lines = null;
			autoSizeNow();
		}

		override public function get height():Number
		{
			return rotation == 0 ? Math.abs(_height * scaleY) : super.height;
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

		private static function widthIn(s:String, f:TextFormat):int
		{
			return TextRender.advanceText(f.font, sizeOf(f), s) + spacingOf(f) * s.length;
		}

		// the width of the text [from, to), each part in its own format
		private function widthRange(from:int, to:int):int
		{
			if (_runs == null)
				return widthOf(_text.substring(from, to));
			var w:int = 0;
			var r:int = runAt(from);
			while (from < to) {
				var end:int = runEnd(r);
				if (end > to)
					end = to;
				w += widthIn(_text.substring(from, end), TextFormat(_runs[r][1]));
				from = end;
				r++;
			}
			return w;
		}

		// a line with parts: as high as its highest part ([3]), its baseline the largest ascent down ([4]),
		// the largest descent ([5]) and leading ([6]). An empty line takes the format at its start.
		private function lineBox(line:Array):void
		{
			var e:int = int(line[0]) + int(line[1]);
			var r:int = runAt(int(line[0]));
			var h:Number = 0;
			var asc:int = 0, desc:int = 0, leading:int = 0;
			do {
				var f:TextFormat = TextFormat(_runs[r][1]);
				var size:int = sizeOf(f);
				var lh:Number = TextRender.lineHeight(f.font, size) + leadingOf(f);
				var a:int = TextRender.ascent(f.font, size);
				var d:int = TextRender.descent(f.font, size);
				if (lh > h)
					h = lh;
				if (a > asc)
					asc = a;
				if (d > desc)
					desc = d;
				if (leadingOf(f) > leading)
					leading = leadingOf(f);
				r++;
			} while (r < _runs.length && int(_runs[r][0]) < e);
			line.push(h, asc, desc, leading);
		}

		// the height of a line (lines from layout())
		private function rowHeight(lines:Array, row:int):Number
		{
			return _runs == null ? lineHeight() : Number(lines[row][3]);
		}

		// how far down a line starts, from the first line's top
		private function rowTop(lines:Array, row:int):Number
		{
			if (_runs == null)
				return row * lineHeight();
			var top:Number = 0;
			for (var i:int = 0; i < row && i < lines.length; i++)
				top += Number(lines[i][3]);
			return top;
		}

		// the lines that fit in the field from a line (0-based) down, one at least
		private function visibleFrom(row:int):int
		{
			if (_runs == null)
				return Math.max(1, int((_height - 4) / Math.max(1, lineHeight())));
			var lines:Array = layout();
			var room:Number = _height - 4;
			var n:int = 0;
			while (row + n < lines.length && room >= Number(lines[row + n][3])) {
				room -= Number(lines[row + n][3]);
				n++;
			}
			return n < 1 ? 1 : n;
		}

		private function layout():Array
		{
			if (_lines != null)
				return _lines;
			if (_read != null && _read.lines != null && _read.width == _width && _read.wrapped == _wordWrap) {
				_lines = _read.lines;
				return _lines;
			}
			_lines = [];
			var maxW:Number = _width - 4;
			var paragraphs:Array = _text.split("\r");
			var start:int = 0;
			for (var p:int = 0; p < paragraphs.length; p++) {
				var para:String = paragraphs[p];
				var paraW:int = widthRange(start, start + para.length);
				if (!_wordWrap || paraW <= maxW) {
					_lines.push([start, para.length, paraW]);
				} else {
					// whole words while they fit; a word longer than the line is broken by characters
					var from:int = 0;
					while (from < para.length) {
						var best:int = -1;
						for (var i:int = from + 1; i <= para.length; i++) {
							if (i == para.length || para.charAt(i) == " ") {
								if (widthRange(start + from, start + i) <= maxW)
									best = i;
								else
									break;
							}
						}
						if (best < 0) {
							best = from + 1;
							while (best < para.length && widthRange(start + from, start + best + 1) <= maxW)
								best++;
						}
						_lines.push([start + from, best - from, widthRange(start + from, start + best)]);
						from = best;
						while (from < para.length && para.charAt(from) == " ")
							from++;
					}
				}
				start += para.length + 1;
			}
			if (_runs != null)
				for (var k:int = 0; k < _lines.length; k++)
					lineBox(_lines[k]);
			if (_read != null) {
				_read.lines = _lines;
				_read.width = _width;
				_read.wrapped = _wordWrap;
			}
			return _lines;
		}

		private function lineHeight():Number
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
			return _runs == null ? lines.length * lineHeight() : rowTop(lines, lines.length);
		}

		public function getLineMetrics(lineIndex:int):TextLineMetrics
		{
			var lines:Array = layout();
			if (lineIndex < 0 || lineIndex >= lines.length)
				throw new RangeError("Error #2006: The supplied index is out of bounds.", 2006);
			var line:Array = lines[lineIndex];
			if (_runs != null)
				return new TextLineMetrics(lineX(line[2], line[0]), line[2], int(line[4]) + int(line[5]) + int(line[6]),
					line[4], line[5], line[6]);
			var asc:Number = TextRender.ascent(fontName(), fontSize());
			var desc:Number = TextRender.descent(fontName(), fontSize());
			var leading:Number = _format.leading == null ? 0 : Number(_format.leading);
			return new TextLineMetrics(lineX(line[2], line[0]), line[2], asc + desc + leading, asc, desc, leading);
		}

		public function getLineText(lineIndex:int):String
		{
			var lines:Array = layout();
			if (lineIndex < 0 || lineIndex >= lines.length)
				throw new RangeError("Error #2006: The supplied index is out of bounds.", 2006);
			// up to where the next line begins: with the line end, or the spaces a wrapped line broke at
			return _text.substring(lines[lineIndex][0], lineIndex + 1 < lines.length ? lines[lineIndex + 1][0] : _text.length);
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
			if (charIndex >= _text.length)
				return -1;
			var lines:Array = layout();
			for (var i:int = lines.length - 1; i >= 0; i--)
				if (charIndex >= lines[i][0])
					return i;
			return -1;
		}

		// ---- the characters and their places: which rules hold at the edges is OpenFL's (openfl.text.TextField, MIT,
		// docs/OPENFL_LICENSE.txt), measured with this field's own layout ----

		// the box of a character in the unscrolled field; null for a line end and for a character that is not there
		public function getCharBoundaries(charIndex:int):Rectangle
		{
			if (charIndex < 0 || charIndex >= _text.length || _text.charAt(charIndex) == "\r")
				return null;
			var lines:Array = layout();
			var row:int = getLineIndexOfChar(charIndex);
			var line:Array = lines[row];
			var f:TextFormat = formatAt(charIndex);
			var tall:int = _runs == null ? TextRender.ascent(fontName(), fontSize()) + TextRender.descent(fontName(), fontSize()) :
				int(line[4]) + int(line[5]);
			return new Rectangle(lineX(line[2], line[0]) + widthRange(line[0], charIndex), 2 + rowTop(lines, row), charWidth(charIndex, f), tall);
		}

		// the character under a point of the field as it is scrolled now, -1 where there is none
		public function getCharIndexAtPoint(x:Number, y:Number):int
		{
			var row:int = getLineIndexAtPoint(x, y);
			if (row < 0)
				return -1;
			var line:Array = layout()[row];
			var from:int = line[0], to:int = from + int(line[1]);
			var right:Number = lineX(line[2], from) - scrollH;
			if (x < right)
				return -1;
			for (var i:int = from; i < to; i++) {
				right += charWidth(i, formatAt(i));
				if (x < right)
					return i;
			}
			return -1;
		}

		// the line under a point of the field as it is scrolled now, however long the line is; -1 below the last one and
		// outside the field
		public function getLineIndexAtPoint(x:Number, y:Number):int
		{
			if (x <= 2 || x > _width || y <= 2 || y > _height)
				return -1;
			var lines:Array = layout();
			var bottom:Number = 2;
			for (var row:int = _scrollV - 1; row < lines.length; row++) {
				bottom += rowHeight(lines, row);
				if (y < bottom)
					return row;
			}
			return -1;
		}

		// a paragraph is what lies between two line ends of the text; the place after the last character belongs to the last one
		public function getFirstCharInParagraph(charIndex:int):int
		{
			if (charIndex < 0 || charIndex > _text.length)
				return -1;
			return charIndex == 0 ? 0 : _text.lastIndexOf("\r", charIndex - 1) + 1;
		}

		// with its line end; asked for the place after the last character that place counts as one too
		public function getParagraphLength(charIndex:int):int
		{
			var start:int = getFirstCharInParagraph(charIndex);
			if (start < 0)
				return -1;
			var end:int = _text.indexOf("\r", charIndex);
			return charIndex == _text.length || end >= 0 ? (end < 0 ? _text.length : end) + 1 - start : _text.length - start;
		}

		private function charWidth(index:int, f:TextFormat):int
		{
			return TextRender.advance(f.font, sizeOf(f), _text.charCodeAt(index)) + spacingOf(f);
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
			if (_runs != null) {
				// the lines that fit from the last one up
				var lines:Array = layout();
				var room:Number = _height - 4;
				var n:int = 0;
				while (n < lines.length && room >= Number(lines[lines.length - 1 - n][3])) {
					room -= Number(lines[lines.length - 1 - n][3]);
					n++;
				}
				return Math.max(1, lines.length - Math.max(1, n) + 1);
			}
			var visible:int = Math.max(1, int((_height - 4) / Math.max(1, lineHeight())));
			return Math.max(1, numLines - visible + 1);
		}

		public function get bottomScrollV():int
		{
			var visible:int = visibleFrom(_scrollV - 1);
			return Math.min(numLines, _scrollV + visible - 1);
		}

		public function get scrollH():int
		{
			return _scrollH;
		}

		public function set scrollH(value:int):void
		{
			_scrollH = Math.max(0, Math.min(value, maxScrollH));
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

		public function get selectedText():String { return _text.substring(selectionBeginIndex, selectionEndIndex); }

		// the selection becomes value, the caret goes after it (nothing selected: value goes in at the caret)
		public function replaceSelectedText(value:String):void
		{
			if (value == null)
				throw new TypeError("Error #2007: Parameter value must be non-null.", 2007);
			var b:int = selectionBeginIndex, e:int = selectionEndIndex;
			value = toCR(value);
			_html = null;
			_text = _text.substring(0, b) + value + _text.substring(e);
			spliceRuns(b, e, value.length);
			_selBegin = _selEnd = b + value.length;
			_lines = null;
			autoSizeNow();
			ensureCaretVisible();
		}

		// ---- input (type INPUT, with the stage's focus) ------------------------------------------
		// the platform sends a key event to stage.focus (platform/flash/flash_port.c key_event)
		private function keyDown(e:KeyboardEvent):void
		{
			if (type != TextFieldType.INPUT || nativeStage() == null || nativeStage().focus != this)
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
			var visible:int = visibleFrom(_scrollV - 1);
			if (row < _scrollV - 1)
				scrollV = row + 1;
			else if (row >= _scrollV - 1 + visible)
				scrollV = row - visible + 2;
			// the same sideways: the caret stays inside the field's width
			var caretX:Number = widthRange(line[0], selectionEndIndex);
			var w:int = int(_width) - 4;
			if (caretX < _scrollH)
				_scrollH = int(caretX);
			else if (w > 0 && caretX > _scrollH + w)
				_scrollH = int(caretX - w);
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
			return new Point(lineX(line[2], line[0]) + widthRange(line[0], selectionEndIndex),
				2 + rowTop(lines, row) + rowHeight(lines, row) / 2);
		}

		// the same for a click: indexAt counts from the text's top left corner, the field shows it scrolled
		private function indexUnder(x:Number, y:Number):int
		{
			return indexAt(x + scrollH, y + rowTop(layout(), _scrollV - 1));
		}

		// the character place nearest to a point of the unscrolled field (the caret after a click)
		private function indexAt(x:Number, y:Number):int
		{
			var lines:Array = layout();
			if (lines.length == 0)
				return 0;
			var row:int;
			if (_runs == null) {
				var lh:Number = lineHeight();
				row = lh > 0 ? int((y - 2) / lh) : 0;
				row = row < 0 ? 0 : row >= lines.length ? lines.length - 1 : row;
			} else {
				row = 0;
				var top:Number = 2 + Number(lines[0][3]);
				while (row < lines.length - 1 && y >= top) {
					row++;
					top += Number(lines[row][3]);
				}
			}
			var start:int = lines[row][0], len:int = lines[row][1];
			var w:Number = lineX(lines[row][2], start);
			var fmt:TextFormat = _format;
			for (var k:int = 0; k < len; k++) {
				if (_runs != null)
					fmt = formatAt(start + k);
				var a:int = TextRender.advance(fmt.font, sizeOf(fmt), _text.charCodeAt(start + k)) + spacingOf(fmt);
				if (x < w + a / 2)
					break;
				w += a;
			}
			return start + k;
		}

		private function mouseDown(e:MouseEvent):void
		{
			if (nativeStage() == null)
				return;
			if (type == TextFieldType.INPUT)
				nativeStage().focus = this; // as Flash: a click on an input field focuses it
			if (selectable || type == TextFieldType.INPUT) {
				_selBegin = _selEnd = _anchor = indexUnder(e.localX, e.localY);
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
			_selEnd = indexUnder(e.localX, e.localY);
			ensureCaretVisible();
		}

		private function mouseUp(e:MouseEvent):void
		{
			_dragging = false;
		}

		// the console's on-screen keyboard (SoftKeyboard, the platform). It starts with the field's text
		// and gives the whole text back, edited (the 3DS swkbd): the part it changed replaces that part
		// of the field, and what is new is typed in, so maxChars and restrict apply as for a key.
		// (Each of its characters was typed in after the caret before: "abc" edited to "abcd" was
		// "abcabcd", audit Y4.)
		public function requestKeyboard():void
		{
			if (type != TextFieldType.INPUT)
				return;
			var got:String = SoftKeyboard.ask(_text, maxChars, restrict);
			if (got == null)
				return;
			take(got);
			// ADAPTATION: OK there is also the ENTER of a real keyboard, which is how a game learns that the text is ready
			// (Don't Shit Your Pants! says a sentence with it). No character: a field of many lines gets no empty one
			dispatchEvent(new KeyboardEvent(KeyboardEvent.KEY_DOWN, true, false, _multiline ? 0 : 13, 13));
			dispatchEvent(new KeyboardEvent(KeyboardEvent.KEY_UP, true, false, _multiline ? 0 : 13, 13));
		}

		// the field's text as the on-screen keyboard gave it back
		private function take(got:String):void
		{
			if (got == _text)
				return;
			var same:int = 0; // the start both have
			while (same < got.length && same < _text.length && got.charAt(same) == _text.charAt(same))
				same++;
			var end:int = 0; // the end both have, after that start
			while (end < got.length - same && end < _text.length - same &&
			       got.charAt(got.length - 1 - end) == _text.charAt(_text.length - 1 - end))
				end++;
			_selBegin = same;
			_selEnd = _text.length - end;
			if (_selEnd > _selBegin)
				edited(false); // the part it took away
			_selEnd = _selBegin;
			for (var i:int = same; i < got.length - end; i++)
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
			_html = null;
			_read = null;
			_text = _text.substring(0, b) + _text.substring(e);
			spliceRuns(b, e, 0);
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
			_html = null;
			_read = null;
			_text = _text.substring(0, b) + ch + _text.substring(e);
			spliceRuns(b, e, ch.length);
			_selBegin = _selEnd = b + ch.length;
			_lines = null;
			autoSizeNow();
			ensureCaretVisible();
			dispatchEvent(new Event(Event.CHANGE));
		}

		// restrict: the characters allowed (TextRestrict.as)
		private function allowed(s:String):Boolean
		{
			return TextRestrict.allows(restrict, s);
		}

		// a line's left edge; its alignment the format's at the line's start
		private function lineX(lineWidth:Number, start:int):Number
		{
			var align:String = formatAt(start).align;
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

		// what the text's picture was made of the last time it was asked; _look counts the changes. Every text on the stage was
		// drawn letter by letter, compared with its texture and copied in every frame, also one that never changes: 18% of
		// the time in GROW CUBE's late game (azahar_profile.py, 2026-12-17)
		private var _look:int = 0;
		private static var _made:int = 0;
		private var _lookId:int = ++_made; // which text it is: another one can have changed as often (T_KeptPicture)
		private var _wasLines:Array; // (a new Array when the text, its font or its width has changed: layout)
		private var _was:TextFormat;
		private var _wasBox:Array;

		// the filter cache's key too (DisplayObject.renderFiltered): a text that did not change keeps its filtered picture
		override public function sigOf(h:Number):Number
		{
			return sigBase((h * 0.97 + _lookId * 1.61803) * 0.97 + contentCacheKey() * 1.13 + 5.7);
		}

		override public function contentCacheKey():int
		{
			var f:TextFormat = _format, w:TextFormat = _was, b:Array = _wasBox, lines:Array = layout();
			var flags:int = (background ? 1 : 0) + (border ? 2 : 0) + (displayAsPassword ? 4 : 0);
			if (w != null && lines == _wasLines && f.font == w.font && f.size == w.size && f.color == w.color && f.align == w.align &&
					f.leading == w.leading && b[0] == _width && b[1] == _height && b[2] == _scrollV && b[3] == _scrollH && b[4] == flags &&
					b[5] == backgroundColor && b[6] == borderColor)
				return _look;
			_wasLines = lines;
			_was = f.copy();
			_wasBox = [_width, _height, _scrollV, _scrollH, flags, backgroundColor, borderColor];
			_look = (_look + 1) & 0x3FFFFFFF; // (-1 means: no cache)
			return _look;
		}

		override public function renderContent(target:BitmapData, m:Matrix, ct:ColorTransform):void
		{
			if (background)
				TextFieldBox.fill(target, m, ct, 0, 0, _width, _height, backgroundColor);
			if (border) {
				TextFieldBox.fill(target, m, ct, 0, 0, _width, 1, borderColor);
				TextFieldBox.fill(target, m, ct, 0, _height - 1, _width, 1, borderColor);
				TextFieldBox.fill(target, m, ct, 0, 0, 1, _height, borderColor);
				TextFieldBox.fill(target, m, ct, _width - 1, 0, 1, _height, borderColor);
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
			if (_runs != null) {
				renderRuns(target, m, lines, rm, gm, bm, am, ro, go, bo, ao);
				return;
			}
			var lh:Number = lineHeight();
			var color:uint = textColor;
			for (var i:int = _scrollV - 1; i < lines.length; i++) {
				var y:Number = 2 + (i - (_scrollV - 1)) * lh;
				if (y > _height)
					break;
				var s:String = _text.substr(lines[i][0], lines[i][1]);
				if (displayAsPassword)
					s = new Array(s.length + 1).join("*");
				TextRender.drawText(target, fontName(), fontSize(), s, lineX(lines[i][2], lines[i][0]) - _scrollH, y, color,
					m.a, m.b, m.c, m.d, m.tx, m.ty, rm, gm, bm, am, ro, go, bo, ao);
			}
		}

		// the lines of a text with parts: each part in its own font, size and colour, on the line's baseline
		private function renderRuns(target:BitmapData, m:Matrix, lines:Array, rm:Number, gm:Number, bm:Number,
			am:Number, ro:Number, go:Number, bo:Number, ao:Number):void
		{
			var top:Number = 2;
			for (var i:int = _scrollV - 1; i < lines.length; i++) {
				if (top > _height)
					break;
				var line:Array = lines[i];
				var x:Number = lineX(line[2], line[0]) - _scrollH;
				var from:int = line[0];
				var to:int = from + int(line[1]);
				var r:int = runAt(from);
				while (from < to) {
					var end:int = runEnd(r);
					if (end > to)
						end = to;
					var f:TextFormat = TextFormat(_runs[r][1]);
					var s:String = _text.substring(from, end);
					var w:int = widthIn(s, f);
					if (displayAsPassword)
						s = new Array(s.length + 1).join("*");
					var size:int = sizeOf(f);
					var color:uint = f.color == null ? 0 : uint(f.color);
					TextRender.drawText(target, f.font, size, s, x, top + int(line[4]) - TextRender.ascent(f.font, size), color,
						m.a, m.b, m.c, m.d, m.tx, m.ty, rm, gm, bm, am, ro, go, bo, ao);
					x += w;
					from = end;
					r++;
				}
				top += Number(line[3]);
			}
		}
	}
}
