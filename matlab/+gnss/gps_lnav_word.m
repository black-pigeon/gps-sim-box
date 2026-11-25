function [word,next,data] = gps_lnav_word(data,previous,terminate)
%GPS_LNAV_WORD Encode one 24-bit source payload to a 30-bit on-air word.
% previous bits [D29* D30*] are packed in bits [2 1], not a full old word.
% terminate solves source d23/d24 so transmitted D29/D30 are both zero.
% Returned data includes the solved bits; word is sent bit 30 (MSB) first.
data=lnav_uint(data,24,'data');previous=lnav_uint(previous,2,'previous');
terminate=lnav_uint(terminate,1,'terminate');
if terminate
    base=bitand(data,uint32(hex2dec('FFFFFC')));
    for candidate=0:3
        trial=bitor(base,uint32(candidate));
        if bitand(lnav_parity(trial,previous),uint32(3))==0
            data=trial;break;
        end
    end
end
payload=data;
if bitget(previous,1),payload=bitxor(payload,uint32(hex2dec('FFFFFF')));end
word=bitor(bitshift(payload,6),lnav_parity(data,previous));
next=uint8(bitand(word,uint32(3)));
end
