// 2026-12-26: Sprite.hitArea was kept and given back, but the mouse still went by the sprite's own drawing: a text or a thin
// picture with a larger invisible hit area could be clicked only on its strokes, and a button whose hit area lies elsewhere
// answered in the wrong place (DisplayObjectContainer.mouseTargetAt, which the platform calls). The AS3 reference: "Designates
// another sprite to serve as the hit area for a sprite"; it can be changed at any time and need not be visible.
// The interactive children keeping their own mouse is not from a Flash trace.
package {
    import flash.display.DisplayObjectContainer;
    import flash.display.InteractiveObject;
    import flash.display.Shape;
    import flash.display.Sprite;

    public class T_HitArea {
        private static function sprite(name:String, parent:DisplayObjectContainer, x:Number, size:Number):Sprite {
            var s:Sprite = new Sprite();
            s.name = name;
            s.graphics.beginFill(0);
            s.graphics.drawRect(0, 0, size, size);
            s.graphics.endFill();
            s.x = x;
            if (parent != null)
                parent.addChild(s);
            return s;
        }

        private static function pick(root:Sprite, x:Number):void {
            var hit:InteractiveObject = root.mouseTargetAt(x, 5);
            trace(x, hit == null ? "nothing" : hit.name);
        }

        public static function run():void {
            var root:Sprite = new Sprite();
            root.name = "root";
            var button:Sprite = sprite("button", root, 0, 10);
            var area:Sprite = sprite("area", root, 50, 20);
            area.visible = false;
            trace("no area");
            pick(root, 5);
            pick(root, 55);
            trace("an area beside it");
            button.hitArea = area;
            pick(root, 5);
            pick(root, 55);
            pick(root, 75);
            trace("a picture in the button");
            var picture:Shape = new Shape();
            picture.graphics.beginFill(0);
            picture.graphics.drawRect(20, 0, 10, 10);
            button.addChild(picture);
            pick(root, 25);
            trace("the area inside the button");
            area.mouseEnabled = false;
            button.addChild(area);
            area.x = 80;
            pick(root, 85);
            trace("the button takes no mouse");
            button.mouseEnabled = false;
            pick(root, 85);
            button.mouseEnabled = true;
            trace("no area again");
            button.hitArea = null;
            pick(root, 5);
            pick(root, 85);
        }
    }
}
