// flash.display.SimpleButton (2026-12-23): the mouse hit the box around hitTestState, also where the shape has a hole or a
// corner cut off (Flash: the shape itself); a pointer dragged off the pressed button showed the up state at once (Flash: over
// until it is released, down again when it comes back) and one pressed elsewhere and dragged onto it pressed it (Flash: only a
// button with trackAsMenu); soundTransform was null.
package {
	import flash.display.BitmapData;
	import flash.display.Shape;
	import flash.display.SimpleButton;
	import flash.display.Sprite;
	import flash.display.Stage;
	import flash.events.MouseEvent;
	import flash.media.SoundTransform;

	public class T_SimpleButtonPointer {
		private static function square(colour:uint):Shape {
			var s:Shape = new Shape();
			s.graphics.beginFill(colour);
			s.graphics.drawRect(0, 0, 20, 20);
			s.graphics.endFill();
			return s;
		}

		private static function shown(b:SimpleButton):String {
			var bd:BitmapData = new BitmapData(20, 20, true, 0);
			bd.draw(b);
			var c:uint = bd.getPixel(5, 5);
			return c == 0xFF0000 ? "up" : c == 0x00FF00 ? "over" : c == 0x0000FF ? "down" : "?";
		}

		private static function send(o:*, type:String, down:Boolean):void {
			var e:MouseEvent = new MouseEvent(type, type != MouseEvent.ROLL_OUT && type != MouseEvent.ROLL_OVER);
			e.buttonDown = down;
			o.dispatchEvent(e);
		}

		public static function run():void {
			var stage:Stage = new Stage(200, 100);
			// a triangle (0,0) (40,0) (0,40) in a sprite moved by 10, the button turned a quarter to the left
			var tri:Shape = new Shape();
			tri.graphics.beginFill(0, 0);
			tri.graphics.moveTo(0, 0);
			tri.graphics.lineTo(40, 0);
			tri.graphics.lineTo(0, 40);
			tri.graphics.endFill();
			tri.x = 10;
			var area:Sprite = new Sprite();
			area.addChild(tri);
			var b:SimpleButton = new SimpleButton(square(0xFF0000), square(0x00FF00), square(0x0000FF), area);
			stage.addChild(b);
			trace(stage.mouseTargetAt(15, 5) == b, stage.mouseTargetAt(45, 35) == b, stage.mouseTargetAt(5, 5) == b);
			b.rotation = -90;
			b.x = 100;
			b.y = 90;
			trace(stage.mouseTargetAt(105, 75) == b, stage.mouseTargetAt(135, 45) == b);
			// a ring: nothing in its middle
			var ring:Shape = new Shape();
			ring.graphics.beginFill(0);
			ring.graphics.drawCircle(20, 20, 20);
			ring.graphics.drawCircle(20, 20, 10);
			ring.graphics.endFill();
			b.hitTestState = ring;
			b.rotation = 0;
			b.x = b.y = 0;
			trace(stage.mouseTargetAt(5, 20) == b, stage.mouseTargetAt(20, 20) == b, stage.mouseTargetAt(1, 1) == b);

			// pressed, off, back, off, released outside
			var log:Array = [];
			send(b, MouseEvent.ROLL_OVER, false); log.push(shown(b));
			send(b, MouseEvent.MOUSE_DOWN, true); log.push(shown(b));
			send(b, MouseEvent.ROLL_OUT, true); log.push(shown(b));
			send(b, MouseEvent.ROLL_OVER, true); log.push(shown(b));
			send(b, MouseEvent.ROLL_OUT, true); log.push(shown(b));
			send(stage, MouseEvent.MOUSE_UP, false); log.push(shown(b));
			trace(log.join(" "));
			// pressed elsewhere, then dragged onto it
			log = [];
			send(b, MouseEvent.ROLL_OVER, true); log.push(shown(b));
			send(b, MouseEvent.ROLL_OUT, true); log.push(shown(b));
			b.trackAsMenu = true;
			send(b, MouseEvent.ROLL_OVER, true); log.push(shown(b));
			send(b, MouseEvent.ROLL_OUT, true); log.push(shown(b));
			trace(log.join(" "));

			trace(b.soundTransform is SoundTransform, b.soundTransform.volume);
			b.soundTransform = new SoundTransform(0.5);
			trace(b.soundTransform.volume);
		}
	}
}
