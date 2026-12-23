package
{
	import flash.display.BitmapData;
	import flash.display.Stage;
	import flash.events.Event;
	import flash.events.KeyboardEvent;
	import flash.events.MouseEvent;
	import flash.events.TextEvent;
	import flash.text.TextField;
	import flash.text.TextFieldType;
	import flash.text.TextFormat;

	// an editable TextField: typing with the stage's focus, maxChars, restrict, TEXT_INPUT (cancel), CHANGE
	public class T_TextField
	{
		private static var changes:int;
		private static var cancel:Boolean;

		private static function changed(e:Event):void
		{
			changes++;
		}

		private static function onInput(e:TextEvent):void
		{
			if (cancel)
				e.preventDefault();
		}

		private static function type(tf:TextField, code:int):void
		{
			// the platform dispatches the key event to stage.focus (platform/flash/flash_port.c)
			tf.dispatchEvent(new KeyboardEvent(KeyboardEvent.KEY_DOWN, true, false, code, code));
		}

		private static function same(a:BitmapData, b:BitmapData):Boolean
		{
			for (var y:int = 0; y < a.height; y++)
				for (var x:int = 0; x < a.width; x++)
					if (a.getPixel32(x, y) != b.getPixel32(x, y))
						return false;
			return true;
		}

		public static function run():void
		{
			var stage:Stage = new Stage(400, 240);
			var tf:TextField = new TextField();
			tf.type = TextFieldType.INPUT;
			tf.maxChars = 3;
			stage.addChild(tf);
			stage.focus = tf;
			tf.addEventListener(Event.CHANGE, changed);
			type(tf, 97); type(tf, 98); type(tf, 99); type(tf, 100); // a b c d: d is over maxChars
			trace(tf.text, changes);
			tf.text = "";
			changes = 0;
			tf.restrict = "0-9";
			type(tf, 120); type(tf, 55); // x is not allowed, 7 is
			trace(tf.text, changes);
			tf.text = "";
			tf.restrict = null;
			changes = 0;
			cancel = true;
			tf.addEventListener(TextEvent.TEXT_INPUT, onInput);
			type(tf, 122); // z: prevented
			tf.removeEventListener(TextEvent.TEXT_INPUT, onInput);
			trace(tf.text.length, changes);
			type(tf, 97); type(tf, 98); // a b
			tf.dispatchEvent(new KeyboardEvent(KeyboardEvent.KEY_DOWN, true, false, 8, 8)); // backspace
			trace(tf.text);
			stage.focus = null;
			type(tf, 99); // c: no focus, not added
			trace(tf.text);
			// a click: an INPUT field takes the focus, the caret goes to the clicked place
			tf.text = "abcd";
			tf.dispatchEvent(new MouseEvent(MouseEvent.MOUSE_DOWN, true, false, 0, 4));
			trace(stage.focus == tf, tf.caretIndex);
			tf.dispatchEvent(new MouseEvent(MouseEvent.MOUSE_DOWN, true, false, 500, 4));
			trace(tf.caretIndex);
			// the on-screen keyboard: its text is typed in, so maxChars and restrict apply
			tf.text = "";
			tf.maxChars = 3;
			SoftKeyboard.answer = function(initial:String, max:int, restrict:String):String { return "wxyz"; };
			tf.dispatchEvent(new MouseEvent(MouseEvent.MOUSE_DOWN, true, false, 0, 4));
			trace(tf.text);
			tf.text = "";
			tf.restrict = "0-9";
			SoftKeyboard.answer = function(initial:String, max:int, restrict:String):String { return "a1b2"; };
			tf.dispatchEvent(new MouseEvent(MouseEvent.MOUSE_DOWN, true, false, 0, 4));
			trace(tf.text);
			// a drag selects from where the mouse went down to where it is (no keyboard text: a drag test)
			SoftKeyboard.answer = null;
			tf.text = "abcd";
			tf.dispatchEvent(new MouseEvent(MouseEvent.MOUSE_DOWN, true, false, 0, 4));
			tf.dispatchEvent(new MouseEvent(MouseEvent.MOUSE_MOVE, true, false, 500, 4, null, false, false, false, true));
			trace(tf.selectionBeginIndex, tf.selectionEndIndex, tf.caretIndex);
			tf.dispatchEvent(new MouseEvent(MouseEvent.MOUSE_UP, true, false, 500, 4));
			// the keyboard starts with the field's text and gives it back edited: it replaces the text,
			// it is not added to it (the 3DS swkbd; "112" before). Only what is new is typed in.
			tf.text = "12";
			SoftKeyboard.answer = function(initial:String, max:int, restrict:String):String { return initial + "3"; };
			tf.dispatchEvent(new MouseEvent(MouseEvent.MOUSE_DOWN, true, false, 0, 4));
			trace(tf.text, tf.caretIndex);
			SoftKeyboard.answer = function(initial:String, max:int, restrict:String):String { return "1"; };
			tf.dispatchEvent(new MouseEvent(MouseEvent.MOUSE_DOWN, true, false, 0, 4));
			trace(tf.text, tf.caretIndex);
			// OK on it is ENTER in the field too (Don't Shit Your Pants! waits for it after every sentence); cancelling is not
			var entered:Array = [];
			var heard:Function = function(e:KeyboardEvent):void { entered.push(e.type + e.keyCode + tf.text); };
			tf.addEventListener(KeyboardEvent.KEY_DOWN, heard);
			tf.addEventListener(KeyboardEvent.KEY_UP, heard);
			SoftKeyboard.answer = function(initial:String, max:int, restrict:String):String { return "45"; };
			tf.dispatchEvent(new MouseEvent(MouseEvent.MOUSE_DOWN, true, false, 0, 4));
			trace(entered.join(" "), tf.text);
			SoftKeyboard.answer = function(initial:String, max:int, restrict:String):String { return null; };
			tf.dispatchEvent(new MouseEvent(MouseEvent.MOUSE_DOWN, true, false, 0, 4));
			trace(entered.length);
			tf.removeEventListener(KeyboardEvent.KEY_DOWN, heard);
			tf.removeEventListener(KeyboardEvent.KEY_UP, heard);
			SoftKeyboard.answer = null;
			tf.dispatchEvent(new MouseEvent(MouseEvent.MOUSE_UP, true, false, 500, 4));
			// displayAsPassword: two texts of one length look the same, and not as the plain one
			var field:TextField = new TextField();
			field.defaultTextFormat = new TextFormat("system", 16);
			field.width = 64;
			field.height = 20;
			var plain:BitmapData = new BitmapData(64, 20, true, 0);
			var secret1:BitmapData = new BitmapData(64, 20, true, 0);
			var secret2:BitmapData = new BitmapData(64, 20, true, 0);
			field.text = "abc";
			plain.draw(field);
			field.displayAsPassword = true;
			secret1.draw(field);
			field.text = "xyz";
			secret2.draw(field);
			trace(same(secret1, secret2), same(plain, secret1));
			// multiline: ENTER makes a new line; HOME/END stay on the caret's line
			tf.multiline = false;
			tf.text = "";
			tf.maxChars = 0;
			tf.restrict = null;
			type(tf, 97); type(tf, 13); type(tf, 98);
			trace(tf.text);
			tf.multiline = true;
			tf.text = "";
			type(tf, 97); type(tf, 13); type(tf, 98);
			trace(tf.text.length, tf.numLines);
			tf.text = "ab\rcd";
			tf.setSelection(4, 4);
			tf.dispatchEvent(new KeyboardEvent(KeyboardEvent.KEY_DOWN, true, false, 0, 36)); // HOME
			trace(tf.caretIndex);
			tf.dispatchEvent(new KeyboardEvent(KeyboardEvent.KEY_DOWN, true, false, 0, 35)); // END
			trace(tf.caretIndex);
			// UP / DOWN keep the x: from a line's start to the start of the line above/below
			tf.setSelection(3, 3);
			tf.dispatchEvent(new KeyboardEvent(KeyboardEvent.KEY_DOWN, true, false, 0, 38)); // UP
			trace(tf.caretIndex);
			tf.setSelection(0, 0);
			tf.dispatchEvent(new KeyboardEvent(KeyboardEvent.KEY_DOWN, true, false, 0, 40)); // DOWN
			trace(tf.caretIndex);
			// scrolling: scrollV follows the caret (height 6: one visible line)
			tf.text = "a\rb\rc";
			tf.height = 6;
			tf.setSelection(5, 5);
			trace(tf.scrollV);
			tf.setSelection(0, 0);
			trace(tf.scrollV);
			// and sideways
			tf.width = 20;
			tf.text = "abcdefghijklmnopqrstuvwxyz";
			tf.setSelection(26, 26);
			trace(tf.scrollH > 0);
			tf.setSelection(0, 0);
			trace(tf.scrollH);
			// a new text starts at the top, not at an old scroll position
			tf.height = 6;
			tf.text = "1\r2\r3\r4\r5";
			tf.scrollV = 5;
			tf.text = "a\rb";
			trace(tf.scrollV);
		}
	}
}
