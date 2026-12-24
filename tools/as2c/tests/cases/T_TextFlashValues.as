package {
	import flash.display.Stage;
	import flash.events.KeyboardEvent;
	import flash.text.TextField;
	import flash.text.TextFormat;

	/** 2026-12-24: what a TextField gives back for its selection, lines, scroll place, format and entities. The values are those
	 * of OpenFL's own test (tests/textfield/src/TextFieldTest.hx, MIT, docs/OPENFL_LICENSE.txt), in the branches it keeps for Flash
	 * where the two differ; OpenFL's CI runs that test on Adobe AIR. Where a line has no such test it says so. */
	public class T_TextFlashValues {
		private static function sel(tf:TextField):String { return tf.selectionBeginIndex + "-" + tf.selectionEndIndex; }

		private static function lines(tf:TextField):String {
			var out:Array = [];
			for (var i:int = 0; i < tf.numLines; i++)
				out.push("[" + tf.getLineText(i).split("\r").join("\\r") + "]" + tf.getLineOffset(i) + "+" + tf.getLineLength(i));
			return out.join(" ");
		}

		public static function run():void {
			// the selection: at the start after text, at the end after htmlText and appendText (Flash Player 32: the end after appendText)
			var tf:TextField = new TextField();
			tf.text = "Hello";
			trace(sel(tf));
			tf.setSelection(4, 2);
			trace(sel(tf));
			tf.text = "";
			trace(sel(tf));
			tf.text = "hello";
			tf.setSelection(1, 3);
			tf.text = "world";
			trace(sel(tf));
			tf.setSelection(1, 3);
			tf.appendText(" world");
			trace(sel(tf), tf.text);
			tf.htmlText = "hello";
			tf.setSelection(1, 3);
			tf.htmlText = "world";
			trace(sel(tf));

			tf.setSelection(1, 3);
			tf.htmlText = "world"; // the same text again: kept (as recorded, see below)
			trace(sel(tf));

			// replaceText: the caret after the new text. An input field with the focus keeps what is selected (both recorded in Adobe
			// AIR: swf2es, tests/player text-field-selection-moves)
			tf.text = "hello world again";
			tf.setSelection(2, 4);
			tf.replaceText(0, 1, "J");
			trace(sel(tf), tf.text);
			var st:Stage = new Stage(), input:TextField = new TextField();
			input.type = "input";
			st.addChild(input);
			st.focus = input;
			input.text = "hello world";
			input.setSelection(2, 4);
			input.replaceText(0, 1, "J");
			trace(sel(input), input.text);

			// a line has its line end with it
			tf = new TextField();
			trace(lines(tf));
			tf.text = "Hello\n";
			trace(lines(tf));
			tf.text = "Hello\nWorld";
			trace(lines(tf));
			try {
				tf.getLineText(2);
			} catch (e:RangeError) {
				trace(e.errorID);
			}
			// (no test there: a wrapped line has the space it broke at, so the lines put together are the text)
			tf = new TextField();
			tf.defaultTextFormat = new TextFormat("system", 16);
			tf.width = 60;
			tf.wordWrap = true;
			tf.text = "one two three four";
			var all:String = "";
			for (var i:int = 0; i < tf.numLines; i++)
				all += tf.getLineText(i);
			trace(tf.numLines > 1, all == tf.text);

			// sideways only as far as there is text
			tf = new TextField();
			tf.text = "Hi";
			tf.scrollH = -1;
			trace(tf.scrollH, tf.maxScrollH);
			tf.scrollH = 1;
			trace(tf.scrollH);
			tf.width = 8;
			tf.text = "a long line";
			tf.scrollH = 5;
			trace(tf.scrollH);
			tf.scrollH = 100000;
			trace(tf.scrollH == tf.maxScrollH, tf.maxScrollH > 5);

			// the default format has no nulls
			var f:TextFormat = new TextField().defaultTextFormat;
			trace(f.leading, f.blockIndent, f.bullet, f.letterSpacing, f.kerning);

			// characters by number; what is no entity stays
			tf = new TextField();
			tf.htmlText = "&#38;&#x27;&#X41;&lt;";
			trace(tf.text);
			tf.htmlText = "a &#; &#x; &#zz; &#0; & b";
			trace(tf.text);
			// text with < in it comes back from htmlText as text
			tf.text = "<b>Hello</b> <i>World</i> & co";
			trace(tf.htmlText.indexOf("&lt;b&gt;Hello&lt;/b&gt; &lt;i&gt;World&lt;/i&gt;") != -1);
			tf.htmlText += "!";
			trace(tf.text);

			// replaceText with its ends the wrong way round (OpenFL: nothing; it gave "hello" + "X" + "ello"), and a line end in it
			tf = new TextField();
			tf.text = "hello";
			tf.replaceText(3, 1, "X");
			trace(tf.text);
			tf.replaceText(1, 3, "X\nY");
			trace(lines(tf));

			// typed after a text was set: it goes in at the caret, and that is the start
			var stage:Stage = new Stage(400, 240);
			tf = new TextField();
			tf.type = "input";
			stage.addChild(tf);
			tf.text = "bc";
			stage.focus = tf;
			tf.dispatchEvent(new KeyboardEvent(KeyboardEvent.KEY_DOWN, true, false, 97, 97));
			trace(tf.text, sel(tf));
		}
	}
}
