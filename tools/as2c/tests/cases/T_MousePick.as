// 2026-12-11: what the mouse goes to where objects overlap (DisplayObjectContainer.mouseTargetAt, which the
// platform calls). A faded splash screen with mouseEnabled = false still took every tap (Microputt's info button):
// the engine gave the hit to its parent. Flash's rules (Ruffle's mouse_pick_avm2): a shape of an object that takes
// no mouse lets an object below it be picked, and only when there is none the parent takes it; between the
// children of a Sprite there is no hit on the Sprite.
package {
    import flash.display.DisplayObjectContainer;
    import flash.display.InteractiveObject;
    import flash.display.Shape;
    import flash.display.Sprite;
    import flash.text.TextField;

    public class T_MousePick {
        private static function box(g:*, x:Number, y:Number, size:Number):void {
            g.beginFill(0);
            g.drawRect(x, y, size, size);
            g.endFill();
        }

        private static function sprite(name:String, parent:DisplayObjectContainer):Sprite {
            var s:Sprite = new Sprite();
            s.name = name;
            parent.addChild(s);
            return s;
        }

        private static function shape(parent:DisplayObjectContainer, x:Number, y:Number, size:Number):void {
            var s:Shape = new Shape();
            box(s.graphics, x, y, size);
            parent.addChild(s);
        }

        private static function pick(root:Sprite, x:Number, y:Number):void {
            var hit:InteractiveObject = root.mouseTargetAt(x, y);
            trace(hit == null ? "nothing" : hit.name);
        }

        public static function run():void {
            var root:Sprite = new Sprite();
            root.name = "root";
            box(sprite("button", root).graphics, 0, 0, 50);

            var splash:Sprite = sprite("splash", root);
            shape(splash, 0, 0, 100);
            splash.mouseEnabled = false;
            pick(root, 10, 10);
            pick(root, 80, 80);

            splash.mouseEnabled = true;
            pick(root, 10, 10);
            root.removeChild(splash);

            var group:Sprite = sprite("group", root);
            shape(group, 0, 0, 5);
            shape(group, 90, 90, 10);
            pick(root, 30, 30);
            pick(root, 92, 92);

            var label:TextField = new TextField();
            label.name = "label";
            label.mouseEnabled = false;
            root.addChild(label);
            pick(root, 20, 15);

            var holder:Sprite = sprite("holder", root);
            holder.mouseEnabled = false;
            box(sprite("inner", holder).graphics, 0, 0, 20);
            pick(root, 10, 10);

            holder.mouseChildren = false;
            pick(root, 10, 10);

            // 2026-12-23, Burrito Bison: a transparent picture over the whole menu lies above its buttons. The interactive
            // children are asked before the shapes, whatever their depths; a shape alone gives its parent
            var menu:Sprite = sprite("menu", new Sprite());
            box(sprite("start", menu).graphics, 0, 0, 20);
            shape(menu, 0, 0, 100);
            pick(menu, 10, 10);
            pick(menu, 60, 60);
        }
    }
}
