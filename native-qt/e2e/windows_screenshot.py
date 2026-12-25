"""Save the visible bounds of a Windows UI Automation control as a PNG."""


def save_window_png(control, path):
    from mss import MSS
    from mss.tools import to_png

    rect = control.rectangle()
    with MSS() as desktop:
        shot = desktop.grab((rect.left, rect.top, rect.right, rect.bottom))
        to_png(shot.rgb, shot.size, output=str(path))
