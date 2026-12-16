package
{
    import flash.display.Shape;

    public class T_GraphicsCopy
    {
        public static function run():void
        {
            var src:Shape = new Shape();
            var dst:Shape = new Shape();
            src.graphics.beginFill(0xff0000);
            src.graphics.drawRect(0, 0, 20, 20);
            src.graphics.endFill();
            for (var i:int = 0; i < 64; i++)
                dst.graphics.copyFrom(src.graphics);
            src.graphics.clear();
            trace(dst.hitTestPoint(10, 10, true), dst.hitTestPoint(30, 10, true));
            dst.graphics.copyFrom(dst.graphics);
            trace(dst.hitTestPoint(10, 10, true));
            dst.graphics.copyFrom(src.graphics);
            trace(dst.hitTestPoint(10, 10, true));
        }
    }
}
