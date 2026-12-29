/** Reviewed MSVC release from app/cards. Changing the Cargo inputs or the
 * Windows build requires reviewing the rendered PNGs and repinning the EXE. */
import {join} from 'node:path';
import {files,sha256} from '../../host/scripts/release-integrity.mjs';

export const CARD_NOTICES = Object.freeze({
  'basalt-desktop-MIT.txt': '93e7240a1399b9cea1a65918ea14baea87d4f1fea60262afaaefca081a80df15',
  'model-icons-NOTICE.txt': 'b5d22c90ad2ee638c7b53e9b99e6a23e9be03a6e3073bf903770791fd58f2190',
});
const windowsCards = '3457d5e1a1787affcf3553519fcf56bf27f25cbcb081c934c713d8817673408b';

export function verifyWindowsCards(dir) {
  const exe = join(dir,'strata-cards.exe');
  const members = files(dir,()=>false).filter(p => p !== join(dir,'.gitignore'));
  if (members.length !== 1 || members[0] !== exe || sha256(exe) !== windowsCards)
    throw new Error('Missing or unreviewed Windows card renderer');
}

export function verifyCardNotices(source,record) {
  for (const [name,pin] of Object.entries(CARD_NOTICES)) {
    if (sha256(join(source,name)) !== pin || record.files['cards/'+name] !== pin)
      throw new Error('Missing or stale card notice: '+name);
  }
}
