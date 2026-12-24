package {
	import flash.events.MouseEvent;
	import flash.geom.Rectangle;
	import flash.text.TextField;
	import flash.text.TextFormat;

	/** 2026-12-24: TextField.getCharBoundaries, getCharIndexAtPoint (three games of the Decision series), getLineIndexAtPoint,
	 * getFirstCharInParagraph, getParagraphLength, selectedText and replaceSelectedText were missing. The rules at the edges are
	 * those of OpenFL's TextField (MIT, docs/OPENFL_LICENSE.txt); not run in Flash Player. A click in a scrolled field put the
	 * caret where the unscrolled text would be. */
	public class T_TextCharPlaces {
		private static function field(text:String, width:Number, height:Number):TextField {
			var tf:TextField = new TextField();
			tf.defaultTextFormat = new TextFormat("system", 16);
			tf.width = width;
			tf.height = height;
			tf.multiline = true;
			tf.text = text;
			return tf;
		}

		// each character is found again at the middle of its own box
		private static function back(tf:TextField, dx:Number = 0, dy:Number = 0):String {
			var out:Array = [];
			for (var i:int = 0; i < tf.length; i++) {
				var r:Rectangle = tf.getCharBoundaries(i);
				out.push(r == null ? "-" : String(tf.getCharIndexAtPoint(r.x + r.width / 2 - dx, r.y + r.height / 2 - dy)));
			}
			return out.join(" ");
		}

		public static function run():void {
			var tf:TextField = field("ab\ncde\n\nf", 100, 100);
			var a:Rectangle = tf.getCharBoundaries(0), b:Rectangle = tf.getCharBoundaries(1), c:Rectangle = tf.getCharBoundaries(3);
			trace(a.x, a.y, b.x == a.x + a.width, b.y == a.y, c.x == a.x, c.y == a.y + tf.getLineMetrics(0).height);
			trace(a.height == tf.getLineMetrics(0).ascent + tf.getLineMetrics(0).descent, a.width + b.width == tf.getLineMetrics(0).width);
			trace(tf.getCharBoundaries(-1), tf.getCharBoundaries(2), tf.getCharBoundaries(9));
			trace(back(tf));
			// the gutter, behind a line's end, an empty line, below the text, outside
			trace(tf.getCharIndexAtPoint(1, 6), tf.getCharIndexAtPoint(90, 6), tf.getCharIndexAtPoint(4, c.y + 1.5 * (c.y - a.y)), tf.getCharIndexAtPoint(4, 95),
				tf.getCharIndexAtPoint(4, -5), tf.getCharIndexAtPoint(4, 101));
			trace(tf.getLineIndexAtPoint(90, 6), tf.getLineIndexAtPoint(4, c.y + 1), tf.getLineIndexAtPoint(4, 95), tf.getLineIndexAtPoint(-1, 6));

			// paragraphs: 0-2 "ab\r", 3-6 "cde\r", 7 "\r", 8 "f", and the place after it
			var out:Array = [];
			for (var i:int = -1; i <= 10; i++)
				out.push(tf.getFirstCharInParagraph(i) + "/" + tf.getParagraphLength(i));
			trace(out.join(" "));
			trace(tf.getLineIndexOfChar(-1), tf.getLineIndexOfChar(2), tf.getLineIndexOfChar(3), tf.getLineIndexOfChar(9), tf.getLineIndexOfChar(10));

			// a centred text, letters of two sizes, a word-wrapped one
			tf = field("wide\ni", 100, 100);
			tf.setTextFormat(new TextFormat(null, null, null, null, null, null, null, null, "center"));
			tf.setTextFormat(new TextFormat(null, 8), 1, 2);
			trace(back(tf), tf.getCharBoundaries(5).x > tf.getCharBoundaries(0).x);
			tf = field("one two three four five six", 60, 100);
			tf.wordWrap = true;
			trace(tf.numLines > 2, tf.getCharIndexAtPoint(4, tf.getCharBoundaries(4).y + 2) > 0);

			// scrolled down and sideways: the boxes stay, the points move with what is seen; a click too
			tf = field("aaaa\nbbbb\ncccc\ndddd\neeee\nffff\ngggg\nhhhh", 24, 40);
			var step:Number = tf.getLineMetrics(0).height;
			tf.scrollV = 4;
			tf.scrollH = 6;
			trace(tf.scrollV, tf.getCharBoundaries(0).y, tf.getCharIndexAtPoint(4, 6), tf.getLineIndexAtPoint(4, 6));
			var box:Rectangle = tf.getCharBoundaries(17);
			trace(tf.getCharIndexAtPoint(box.x + 1 - tf.scrollH, box.y + 1 - 3 * step));
			new flash.display.Stage(400, 240).addChild(tf);
			tf.dispatchEvent(new MouseEvent(MouseEvent.MOUSE_DOWN, true, false, box.x - tf.scrollH, box.y + 1 - 3 * step));
			trace(tf.caretIndex);

			// the selection
			tf = field("hello world", 200, 40);
			trace("[" + tf.selectedText + "]");
			tf.setSelection(0, 5);
			trace(tf.selectedText);
			tf.replaceSelectedText("good\nbye");
			trace(tf.text.split("\r").join("|"), tf.selectionBeginIndex, tf.selectionEndIndex, tf.numLines);
			tf.replaceSelectedText("!");
			trace(tf.text.split("\r").join("|"), tf.caretIndex);
			try {
				tf.replaceSelectedText(null);
			} catch (e:TypeError) {
				trace(e.errorID);
			}
		}
	}
}
