package {
	import flash.display.InteractiveObject;
	import flash.display.SimpleButton;
	import flash.display.Sprite;
	import flash.display.Stage;
	import flash.events.Event;
	import flash.events.FocusEvent;
	import flash.events.MouseEvent;
	import flash.text.TextField;

	/** 2026-12-24: stage.focus was a plain field, so FOCUS_IN and FOCUS_OUT were never sent (a game that hides its hint text when
	 * the name field is touched, or keeps the keys while it has the focus, was never told). Which object hears what, and the
	 * values of tabEnabled and tabIndex, are OpenFL's own tests (tests/displayobject/src/FocusEventTest.hx and
	 * InteractiveObjectTest.hx, tests/textfield/src/TextFieldTest.hx, MIT, docs/OPENFL_LICENSE.txt), in the branches for Flash;
	 * OpenFL's CI runs them on Adobe AIR. */
	public class T_StageFocus {
		private static function make(name:String, parent:Sprite):Sprite {
			var s:Sprite = new Sprite();
			s.name = name;
			if (parent != null)
				parent.addChild(s);
			return s;
		}

		private static function named(o:Object):String { return o == null ? "null" : o.name; }

		private static var stage:Stage;

		private static function heard(e:FocusEvent):void {
			trace(e.type, e.eventPhase, named(e.currentTarget), "target", named(e.target), "other", named(e.relatedObject), "focus", named(stage.focus));
		}

		public static function run():void {
			stage = new Stage(400, 240);
			var root:Sprite = make("root", null);
			stage.addChild(root);
			var old1:Sprite = make("old1", root), old2:Sprite = make("old2", old1), new1:Sprite = make("new1", root), new2:Sprite = make("new2", new1);
			stage.focus = old2;
			for each (var s:Sprite in [root, old1, old2, new1, new2]) {
				s.addEventListener(FocusEvent.FOCUS_IN, heard);
				s.addEventListener(FocusEvent.FOCUS_IN, heard, true);
				s.addEventListener(FocusEvent.FOCUS_OUT, heard);
				s.addEventListener(FocusEvent.FOCUS_OUT, heard, true);
			}
			stage.focus = new2;
			trace("the same again");
			stage.focus = new2;
			trace("nobody");
			stage.focus = null;

			// a click on an input field gives it the focus
			var tf:TextField = new TextField();
			tf.name = "field";
			tf.type = "input";
			stage.addChild(tf);
			tf.addEventListener(FocusEvent.FOCUS_IN, heard);
			tf.dispatchEvent(new MouseEvent(MouseEvent.MOUSE_DOWN, true, false, 4, 4));
			var any:Object = stage;
			trace(any.focus == tf);
			any.focus = null;
			trace(stage.focus);

			// the tab order's values
			var told:int = 0;
			var o:Sprite = new Sprite();
			o.addEventListener(Event.TAB_ENABLED_CHANGE, function(e:Event):void { told++; });
			o.addEventListener(Event.TAB_INDEX_CHANGE, function(e:Event):void { told += 100; });
			trace(o.tabEnabled, o.tabIndex);
			o.buttonMode = true;
			trace(o.tabEnabled);
			o.tabEnabled = false;
			trace(o.tabEnabled, told);
			o.buttonMode = false;
			o.buttonMode = true;
			trace(o.tabEnabled);
			o.tabEnabled = true;
			trace(o.tabEnabled, told);
			o.tabIndex = 5;
			o.tabIndex = 5;
			o.tabIndex = 0;
			trace(o.tabIndex, told);
			try {
				o.tabIndex = -5;
			} catch (e:RangeError) {
				trace(e.errorID, o.tabIndex);
			}
			trace(new SimpleButton().tabEnabled);
			tf = new TextField();
			trace(tf.tabEnabled);
			tf.type = "input";
			trace(tf.tabEnabled);
			tf.tabEnabled = false;
			tf.type = "dynamic";
			tf.type = "input";
			trace(tf.tabEnabled);
			trace(Event.COPY, Event.CUT, Event.PASTE, Event.SELECT_ALL, Event.TAB_CHILDREN_CHANGE);
		}
	}
}
