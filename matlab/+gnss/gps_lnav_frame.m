function [words,next,data,back]=gps_lnav_frame(e,t,options,previous,page4,page5)
%GPS_LNAV_FRAME One 30-second frame, using explicit same-number SF4/5 pages.
page4=lnav_page_record(page4,4);page5=lnav_page_record(page5,5);
if page4.page~=page5.page,error('gnss:LnavPage','SF4/5 page numbers must match');end
[first,next,source,back]=gnss.gps_lnav_ephemeris(e,t,options,previous);
t=gnss.gps_time(t.week,t.tow);
gnss.sat_state(back,gnss.gps_time(t.week,t.tow+30));
words=zeros(5,10,'uint32');data=words;
words(1:3,:)=first;data(1:3,:)=source;
pages={page4,page5};
for sf=4:5
    p=pages{sf-3};
    if isfield(p,'validity')
        first=gnss.gps_time(t.week,t.tow+6*(sf-1));last=gnss.gps_time(t.week,t.tow+6*sf);
        v=p.validity;
        if (first.week-v.start_time.week)*604800+first.tow-v.start_time.tow<0 ...
                || (last.week-v.end_time.week)*604800+last.tow-v.end_time.tow>0
            error('gnss:LnavValidity','Page does not cover the complete6second transmission');
        end
    end
    data(sf,1)=source(1,1);
    data(sf,2)=uint32(mod(t.tow+6*sf,604800)/6*128 ...
        +double(options.alert)*64+double(options.anti_spoof)*32+sf*4);
    data(sf,3:10)=pages{sf-3}.payload;
    for word=1:10
        [words(sf,word),next,data(sf,word)]=gnss.gps_lnav_word( ...
            data(sf,word),next,word==2 || word==10);
    end
end
end
