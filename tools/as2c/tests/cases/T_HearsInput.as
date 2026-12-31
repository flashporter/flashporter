// 2026-12-31: does the program notice anything the player could do now (Stage.nativeHearsInput)? A film that does not is made
// ahead of the screen, so that a slow frame of it is not seen (platform/3ds/framelead.h); a game with a listener or a
// button on the stage is not, its answer to a press would come late.
package {
    import flash.display.DisplayObject;
    import flash.display.MovieClip;
    import flash.display.Shape;
    import flash.display.SimpleButton;
    import flash.display.Sprite;
    import flash.display.Stage;
    import flash.events.Event;
    import flash.events.KeyboardEvent;
    import flash.events.MouseEvent;
    import flash.text.TextField;
    import flash.text.TextFieldType;

    public class T_HearsInput {
        private static function nothing(e:Event):void {}

        private static function say(what:String, stage:Stage):void {
            trace(what + ": " + stage.nativeHearsInput());
        }

        public static function run():void {
            var stage:Stage = new Stage();
            DisplayObject.pointerRead = false;
            var film:Sprite = new Sprite();
            var inner:Sprite = new Sprite();
            stage.addChild(film);
            film.addChild(inner);
            film.addEventListener(Event.ENTER_FRAME, nothing);
            say("a film", stage);

            var text:TextField = new TextField();
            inner.addChild(text);
            say("a text", stage);
            text.type = TextFieldType.INPUT;
            say("a text to write in", stage);
            text.type = TextFieldType.DYNAMIC;
            text.addEventListener(MouseEvent.MOUSE_DOWN, nothing);
            say("a text with a listener", stage);
            text.removeEventListener(MouseEvent.MOUSE_DOWN, nothing);

            inner.addEventListener(MouseEvent.CLICK, nothing);
            say("a click deep inside", stage);
            film.visible = false;
            say("not shown", stage);
            film.visible = true;
            film.removeChild(inner);
            say("not on the stage", stage);

            var area:Shape = new Shape();
            var button:SimpleButton = new SimpleButton(area, area, area, area);
            film.addChild(button);
            say("a button", stage);
            button.enabled = false;
            say("a button that is off", stage);
            film.removeChild(button);

            stage.addEventListener(KeyboardEvent.KEY_DOWN, nothing);
            say("keys", stage);
            stage.removeEventListener(KeyboardEvent.KEY_DOWN, nothing);
            say("no keys any more", stage);

            var movie:MovieClip = new MovieClip(); // the AVM1 player's: its own listener is not the movie's
            film.addChild(movie);
            movie.nativeIsMovie = true;
            movie.addEventListener(MouseEvent.MOUSE_DOWN, nothing);
            say("the player of an old movie", stage);
            film.removeChild(movie);

            var x:Number = film.mouseX;
            say("the pointer was read", stage);
            say("and not since", stage);
        }
    }
}
