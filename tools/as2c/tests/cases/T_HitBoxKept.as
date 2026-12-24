package
{
	import flash.display.Bitmap;
	import flash.display.BitmapData;
	import flash.display.DisplayObject;
	import flash.display.Shape;
	import flash.display.Sprite;
	import flash.text.TextField;

	// 2026-12-23, Alter: its physics asks hitTestObject of every body against every other, and each call measured both with
	// all their children again (120 ms of a frame). A box is kept now until something of the display tree is written; every
	// way to change one is tried here right after a test that kept it. The last line counts the measuring.
	public class T_HitBoxKept
	{
		private static var a:Sprite, b:Sprite;

		private static function hit(what:String):void
		{
			trace(what, a.hitTestObject(b), b.hitTestObject(a), a.hitTestObject(b));
		}

		private static function box(w:Number, h:Number):Shape
		{
			var s:Shape = new Shape();
			s.graphics.beginFill(0xff0000);
			s.graphics.drawRect(0, 0, w, h);
			s.graphics.endFill();
			return s;
		}

		public static function run():void
		{
			var world:Sprite = new Sprite(), other:Sprite = new Sprite();
			a = new Sprite();
			b = new Sprite();
			world.addChild(a);
			world.addChild(other);
			other.addChild(b);
			var inA:Shape = box(10, 10);
			a.addChild(inA);
			b.addChild(box(10, 10));
			hit("on each other");
			b.x = 20;
			hit("b.x = 20");
			inA.scaleX = 3;
			hit("a child's scaleX = 3");
			inA.scaleX = 1;
			hit("back");
			a.x += 15;
			hit("a.x += 15");
			a.y--;
			a.y -= 10;
			hit("a.y -= 11");
			a.y++;
			a.y++;
			hit("a.y++ twice");
			other.x = 100;
			hit("a parent's x");
			other.x = 0;
			hit("back");
			a.rotation = 180;
			hit("rotation");
			a.rotation = 0;
			a.removeChild(inA);
			hit("no child");
			a.addChild(inA);
			hit("the child again");
			a.addChildAt(b, 0);
			hit("b in a");
			b.x = -500;
			hit("b far away in a");
			other.addChild(b);
			b.x = 400;
			hit("b far away in the other");
			b.graphics.beginFill(0);
			b.graphics.drawRect(-400, 0, 50, 50);
			hit("drawn in b");
			b.graphics.clear();
			hit("cleared");
			var picture:Bitmap = new Bitmap();
			picture.x = -400;
			b.addChild(picture);
			hit("an empty Bitmap");
			picture.bitmapData = new BitmapData(60, 60, false, 0);
			hit("its bitmapData");
			picture.bitmapData = null;
			var text:TextField = new TextField();
			b.x = -100;
			text.width = 5;
			b.addChild(text);
			hit("a TextField of 5 pixels");
			text.width = 200;
			hit("of 200");
			// by name, and through a value without a type
			var any:* = b, name:String = "x";
			any.y = 300;
			hit("any.y = 300");
			any["y"] = 0;
			hit("back");
			b[name] = 2000;
			hit("b[name] = 2000");
			// the test in the value that is written
			b.x = a.hitTestObject(b) ? 5000 : -100;
			hit("x from the test");
			b.x = a.hitTestObject(b) ? 5000 : -100;
			hit("x from the test again");
			// how often a body is measured
			var one:Counted = new Counted(), two:Counted = new Counted();
			world.addChild(one);
			world.addChild(two);
			for (var i:int = 0; i < 20; i++)
				one.hitTestObject(two);
			Counted.count = 0;
			for (i = 0; i < 20; i++)
				one.hitTestObject(two);
			trace("measured", Counted.count);
			two.x = 3;
			trace(one.hitTestObject(two), Counted.count);
			// the same number again, and another object that is moved, change nothing of these two
			Counted.count = 0;
			two.x = 3;
			a.x = 7;
			any.x = 9;
			var plain:* = new Plain();
			plain.what = one;
			plain.count = 5;
			trace("measured", one.hitTestObject(two), Counted.count);
			// many writes to others keep it (after 64 of them it was given up: Alter's 60 bodies were measured 290 times a frame)
			Counted.count = 0;
			for (i = 0; i < 40; i++) {
				for (var k:int = 0; k < 10; k++)
					a.x = i * 10 + k;
				one.hitTestObject(two);
			}
			for (i = 0; i < 500; i++)
				a.x = i;
			one.hitTestObject(two);
			for (i = 0; i < 5000; i++)
				a.x = i;
			one.hitTestObject(two);
			trace("measured", Counted.count);
			// more objects than are remembered
			var many:Array = [];
			for (i = 0; i < 1500; i++)
				many.push(new Shape());
			for (i = 0; i < 1500; i++)
				many[i].x = i + 1;
			trace(one.hitTestObject(two), Counted.count > 0);
			// what is moved goes away before the next test: its writes and the leaving are both seen
			var inTwo:Shape = box(5, 5);
			inTwo.x = 90;
			two.addChild(inTwo);
			one.x = 80;
			trace("the child of two", one.hitTestObject(two));
			inTwo.x = 91;
			two.removeChild(inTwo);
			inTwo.x = 80;
			trace("gone", one.hitTestObject(two));
			world.x = 1;
			one.x = 3;
			trace("on each other", one.hitTestObject(two));
			// a picture that no Bitmap shows is disposed of (the engine's own layers, several a frame): all boxes were measured again
			Counted.count = 0;
			for (i = 0; i < 20; i++) {
				var loose:BitmapData = new BitmapData(30, 30, false, 0);
				loose.dispose();
				one.hitTestObject(two);
			}
			trace("measured", Counted.count);
			// one that a Bitmap shows: that is empty now
			var shown:BitmapData = new BitmapData(50, 50, false, 0);
			var far:Bitmap = new Bitmap(shown);
			far.x = 500;
			two.addChild(far);
			one.x = 520;
			trace("on the picture", one.hitTestObject(two));
			shown.dispose();
			trace("it is disposed of", one.hitTestObject(two));
			// one of many children moves in each frame: the others are not looked at again (Alter's 19 sections of up to 106 children)
			var crowd:Sprite = new Sprite();
			for (i = 0; i < 50; i++) {
				var member:Counted = new Counted();
				member.x = i * 10;
				crowd.addChild(member);
			}
			world.addChild(crowd);
			one.hitTestObject(crowd);
			crowd.getChildAt(9).y = 1;
			one.hitTestObject(crowd);
			Counted.count = 0;
			for (i = 0; i < 20; i++) {
				crowd.getChildAt(9).y = 100 + i;
				one.hitTestObject(crowd);
			}
			trace("measured", Counted.count <= 20);
		}
	}
}

import flash.display.Sprite;

class Plain
{
	public var what:Object, count:int;
}

class Counted extends Sprite
{
	public static var count:int = 0;

	// (the library's own function: what a measure asks of an object)
	override public function contentBox():Boolean
	{
		count++;
		boxL = boxT = 0;
		boxR = boxB = 10;
		return true;
	}
}
