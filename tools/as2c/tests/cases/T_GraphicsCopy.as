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
            trace(dst.hitShapeAt(10, 10), dst.hitShapeAt(30, 10));
            dst.graphics.copyFrom(dst.graphics);
            trace(dst.hitShapeAt(10, 10));
            dst.graphics.copyFrom(src.graphics);
            trace(dst.hitShapeAt(10, 10));
        }
    }
}
