# The game's file reads

How the game reads files in the background, and the one bug in it that the recomp corrects (2.0.0 only).

## Jobs

A read is started by `main+0x13b8550`. It returns a job from a fixed pool in the file system's state: the job holds
the file's name (`+0x94`), its state, the buffer and its listener (`+0x60`), the object that is told when the read
ends. When a read has ended and its listener was told, the job is free and the next read can get it. `main+0x13a0790`
cancels the read of a job: the listener is removed and is told nothing.

Menu pages use a request table (`main+0x924db0`). A page's layout names other layouts and textures, and the page loads
them one after another, each when the one before it has arrived. Nothing limits how long it waits.

## The wrong cancel

Another reader keeps one holder object per file (step `main+0x31aa04`, destructor `main+0x31a980`). The holder notes
its read's job at `+0x18` and cancels that job when nobody uses the file any more. It forgets the job when the read
succeeded, but not when the read failed. Some of its files are optional and do not exist, so a few holders keep the
address of a free job in every start.

They are let go while the game leaves the title screen, when it also reads the layouts the menu pages share. If one of
those reads has the same job by then, the holder cancels it. The layout never arrives, and the first page that needs
it never appears and takes no button: the game has to be closed. It is a matter of timing, so most starts are fine.

## The correction

`runtime/file_cancel.c` looks at the job in every step of the holder and in its destructor. A job says whether it is
in use (`+0x1f8`), and the holder is the listener of its own read. So a job that is free or has another listener is
not the holder's any more, and the holder forgets it. With no job to cancel it is let go a few steps later, like a
holder whose read succeeded. The log names the first eight jobs that another read had by then (`file cancel: ...`).
There is no setting. `recomp/file_cancel.py` adds the two calls and checks the build; another version of the game is
left as it is.

Over a hundred other places in the game cancel reads through the same function. It gets only the job, not who asks, so
it cannot tell whose read it is. They are left as they are.
