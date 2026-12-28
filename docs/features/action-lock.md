# Action lock

`ActionLock` removes the message "can't do this now, try again later" after an attack or a hit. The client shows it for equipment, channel, cash shop, auction, scrolls, pets and the hired merchant. TMS113 and TMS121, switched by `NoActionLock` in `Hook.ini`; nothing is changed when it is `false`.

- `CUser+0x394` is 5000 during an action. The eight places that show the message (string pool 0xCA) test it with a `jle`, which becomes a `jmp`. Their other checks stay, such as a dead player, a forbidden map or an unanswered request.
- Don't clear the field instead. Other places read it without a message: chairs, following a player and some items. They still wait until the action is over.
