// A reader, an editor who may do what a reader may, and Ann, an editor who may also invite.
import { Permissions } from '../permissions.js';

const rights = new Permissions();
rights.grant('reader', 'notes.read');
rights.grant('editor', 'notes.*');
rights.include('editor', 'reader');
rights.include('ann', 'editor');
rights.grant('ann', 'users.invite');
for (const [who, action] of [['reader', 'notes.read'], ['reader', 'notes.edit'], ['ann', 'notes.edit'], ['ann', 'users.invite'], ['ann', 'users.delete'], ['bob', 'notes.read']]) {
  console.log(who.padEnd(6), action.padEnd(13), rights.can(who, action) ? 'yes' : 'no');
}
console.log('the reader includes the editor:', rights.include('reader', 'editor'));
rights.revoke('ann', 'users.invite');
console.log('ann may still invite:', rights.can('ann', 'users.invite'));
