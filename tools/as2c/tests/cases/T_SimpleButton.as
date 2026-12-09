package
{
	import flash.display.BitmapData;
	import flash.display.DisplayObject;
	import flash.display.InteractiveObject;
	import flash.display.SimpleButton;
	import flash.display.Sprite;
	import flash.display.Stage;
	import flash.events.MouseEvent;

	// GAP-04 (audit/converters/AS2C_GAP_REPORT.md): SimpleButton and its four states.
	// First what can be observed of the class itself: construction, state preservation,
	// defaults, mutation and inheritance. Then the behaviour:
	// * hitTestPoint tests the state drawn now; the mouse (mouseTargetAt) goes by
	//   hitTestState, in the button's space; no hitTestState: inactive for the mouse;
	//   enabled = false: no mouse hit (Flash: mouse picking and hitTestPoint differ for a
	//   button, Ruffle's mouse_pick_avm2 against hit_test_shape);
	// * the state drawn follows the pointer events the platform sends to the target
	//   (platform/flash/flash_port.c: rollOver / mouseDown / mouseUp / click / rollOut):
	//   up -> over -> down -> over -> up, read from a BitmapData.draw of the button;
	// * an event sent at the button as the platform sends it (the object mouseTargetAt
	//   finds) reaches its listener once and bubbles to the stage.
	public class T_SimpleButton
	{
		// a 20 x 20 square of one colour
		private static function state(fill:uint):Sprite
		{
			var s:Sprite = new Sprite();
			s.graphics.beginFill(fill);
			s.graphics.drawRect(0, 0, 20, 20);
			s.graphics.endFill();
			return s;
		}

		// the colour of the state the button draws now
		private static function shown(b:SimpleButton):String
		{
			var bd:BitmapData = new BitmapData(20, 20, true, 0);
			bd.draw(b);
			return bd.getPixel32(5, 5).toString(16);
		}

		public static function run():void
		{
			var up:Sprite = new Sprite();
			var over:Sprite = new Sprite();
			var down:Sprite = new Sprite();
			var hit:Sprite = new Sprite();
			var button:SimpleButton = new SimpleButton(up, over, down, hit);
			trace(button.upState == up, button.overState == over, button.downState == down, button.hitTestState == hit);
			trace(button.enabled, button.useHandCursor, button.trackAsMenu);
			button.enabled = false;
			button.useHandCursor = false;
			trace(button.enabled, button.useHandCursor);
			trace(button is SimpleButton, button is InteractiveObject, button is DisplayObject);
			var plain:DisplayObject = button;
			trace(plain != null, button.hitTestState != null);

			// ---- hit test: the drawn state for hitTestPoint, the hit area for the mouse ----
			var red:Sprite = state(0xFF0000);
			var green:Sprite = state(0x00FF00);
			var blue:Sprite = state(0x0000FF);
			var area:Sprite = new Sprite();
			area.graphics.beginFill(0);
			area.graphics.drawRect(0, 0, 10, 10);
			area.graphics.endFill();
			area.x = 30; // 10 x 10 at (30, 0) in the button's space
			var b:SimpleButton = new SimpleButton(red, green, blue, area);
			b.x = 50;
			b.y = 20;
			trace(b.hitTestPoint(55, 25), b.hitTestPoint(85, 25)); // true false: the up state is at 50..70
			var stage:Stage = new Stage(200, 100);
			stage.addChild(b);
			trace(stage.mouseTargetAt(85, 25) == b, stage.mouseTargetAt(55, 25) == b); // true false: the hit area
			b.enabled = false;
			trace(stage.mouseTargetAt(85, 25) == b, b.hitTestPoint(55, 25)); // false true: no mouse, still drawn
			b.enabled = true;
			var noHit:SimpleButton = new SimpleButton(red, green, blue, null);
			noHit.x = 120;
			stage.addChild(noHit);
			trace(stage.mouseTargetAt(125, 10) == noHit, noHit.hitTestPoint(125, 10)); // false true: no hit area, still drawn

			// ---- the state drawn: up, over, down, over, up ----
			trace(shown(b));
			b.dispatchEvent(new MouseEvent(MouseEvent.ROLL_OVER));
			trace(shown(b));
			b.dispatchEvent(new MouseEvent(MouseEvent.MOUSE_DOWN));
			trace(shown(b));
			b.dispatchEvent(new MouseEvent(MouseEvent.MOUSE_UP));
			trace(shown(b));
			b.dispatchEvent(new MouseEvent(MouseEvent.ROLL_OUT));
			trace(shown(b));
			b.dispatchEvent(new MouseEvent(MouseEvent.ROLL_OVER));
			b.enabled = false;
			trace(shown(b)); // disabled: the up state
			b.enabled = true;

			// ---- an event at the target reaches the button's listener once, and bubbles ----
			var log:Array = [];
			b.addEventListener(MouseEvent.CLICK, function(e:MouseEvent):void { log.push("click:" + (e.target == b)); });
			stage.addEventListener(MouseEvent.CLICK, function(e:MouseEvent):void { log.push("stage:" + (e.currentTarget == stage) + ":" + e.eventPhase); });
			var target:InteractiveObject = stage.mouseTargetAt(85, 25);
			target.dispatchEvent(new MouseEvent(MouseEvent.CLICK, true));
			trace(log.join(","));
			trace(shown(b)); // a click leaves it over
		}
	}
}
