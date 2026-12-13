// Exact 2x2 skew matrix on DisplayObject: transforms, bounds, hitTestPoint(shapeFlag), and clear via rotation.
package {
    import flash.display.BitmapData;
    import flash.display.Shape;
    import flash.display.Sprite;
    import flash.geom.Point;

    public class T_DisplaySkew {
        public static function run():void {
            var s:Shape = new Shape();
            s.graphics.beginFill(0xFF0000);
            s.graphics.drawRect(0, 0, 20, 20);
            s.graphics.endFill();
            s.x = 10;
            s.y = 10;
            s.setMatrix2x2(1, 0, 1, 1);

            var g:Point = s.localToGlobal(new Point(0, 10));
            trace(Math.round(g.x), Math.round(g.y));
            var l:Point = s.globalToLocal(new Point(20, 20));
            trace(Math.round(l.x), Math.round(l.y));
            trace(Math.round(s.width), Math.round(s.height));
            trace(s.hitTestPoint(25, 20, true), s.hitTestPoint(12, 20, true));

            var root:Sprite = new Sprite();
            root.addChild(s);
            var bd:BitmapData = new BitmapData(50, 40, true, 0);
            bd.draw(root);
            trace((bd.getPixel32(25, 20) >>> 24) > 0, (bd.getPixel32(12, 20) >>> 24) > 0);

            var beforeClear:Boolean = s.hitTestPoint(35, 20, true);
            s.rotation = 0;
            trace(s.hitTestPoint(35, 20, true), s.hitTestPoint(12, 20, true) && beforeClear);
        }
    }
}
