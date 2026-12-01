#include <math.h>
#include "gnss_orbit.h"
#include "navigation_internal.h"
int gnss_gps_time_add(gnss_gps_time t,double seconds,gnss_gps_time *out,gnss_error *error)
{
    if(!out || !gnss_time_valid(t) || !isfinite(seconds) || fabs(seconds)>604800.*1000000)
        return gnss_fail(error,GNSS_E_ARGUMENT,0,"Invalid GPST addition");
    double tow=t.tow+seconds,shift=floor(tow/604800.),week=t.week+shift;
    if(week<0 || week>1000000) return gnss_fail(error,GNSS_E_RANGE,0,"GPST addition out of range");
    gnss_gps_time result={(int32_t)week,tow-shift*604800.};
    if(!gnss_time_valid(result)) return gnss_fail(error,GNSS_E_RANGE,0,"GPST addition lost precision");
    *out=result;return gnss_fail(error,0,0,"");
}
/* The input record has already passed gnss_eph_quantize. Age depends on
 * the instant, so still check it every time the solver evaluates the orbit. */
static int satellite_state(const gnss_ephemeris *e,gnss_gps_time t,gnss_satellite_state *out,gnss_error *error)
{
    int rc=gnss_eph_age(e,t,error);if(rc) return rc;
    double tk=gnss_time_delta(t,(gnss_gps_time){e->week,e->toe});
    double tc=gnss_time_delta(t,(gnss_gps_time){e->toc_week,e->toc});
    const double omega=7.2921151467e-5;
    double a=e->sqrta*e->sqrta,n=sqrt(3.986005e14/(a*a*a))+e->deltan,m=e->m0+n*tk,E=m;
    int converged=0;
    for(int k=0;k<30;++k) {
        double step=(E-e->ecc*sin(E)-m)/(1-e->ecc*cos(E));E-=step;
        if(fabs(step)<1e-14) {converged=1;break;}
    }
    if(!converged) return gnss_fail(error,GNSS_E_RANGE,0,"Kepler solve failed");
    double den=1-e->ecc*cos(E),edot=n/den,sq=sqrt(1-e->ecc*e->ecc);
    double phi=atan2(sq*sin(E),cos(E)-e->ecc)+e->aop,phidot=sq*edot/den;
    double c2=cos(2*phi),s2=sin(2*phi);
    double u=phi+e->cuc*c2+e->cus*s2,r=a*den+e->crc*c2+e->crs*s2;
    double inc=e->inc0+e->idot*tk+e->cic*c2+e->cis*s2;
    double udot=phidot*(1+2*(e->cus*c2-e->cuc*s2));
    double rdot=a*e->ecc*sin(E)*edot+2*phidot*(e->crs*c2-e->crc*s2);
    double idot=e->idot+2*phidot*(e->cis*c2-e->cic*s2);
    double node=e->omg0+(e->omgdot-omega)*tk-omega*e->toe,node_dot=e->omgdot-omega;
    double x=r*cos(u),y=r*sin(u),xdot=rdot*cos(u)-y*udot,ydot=rdot*sin(u)+x*udot;
    double cn=cos(node),sn=sin(node),ci=cos(inc),si=sin(inc),tmp=ydot*ci-y*si*idot;
    gnss_satellite_state state;
    state.position_m[0]=x*cn-y*ci*sn;state.position_m[1]=x*sn+y*ci*cn;state.position_m[2]=y*si;
    state.velocity_mps[0]=xdot*cn-tmp*sn-node_dot*state.position_m[1];
    state.velocity_mps[1]=xdot*sn+tmp*cn+node_dot*state.position_m[0];
    state.velocity_mps[2]=ydot*si+y*ci*idot;
    double relativity=-4.442807633e-10*e->ecc*e->sqrta;
    state.clock_s=e->af0+e->af1*tc+e->af2*tc*tc+relativity*sin(E)-e->tgd;
    state.clock_drift_sps=e->af1+2*e->af2*tc+relativity*cos(E)*edot;
    *out=state;return gnss_fail(error,0,0,"");
}
int gnss_satellite_state_at(const gnss_ephemeris *e,gnss_gps_time t,gnss_satellite_state *out,gnss_error *error)
{
    if(!e || !out) return gnss_fail(error,GNSS_E_ARGUMENT,0,"Missing satellite input/output");
    gnss_ephemeris checked;int rc=gnss_eph_quantize(e,&checked,error);
    return rc?rc:satellite_state(e,t,out,error);
}
static int solve(const gnss_ephemeris *e,gnss_gps_time t,const double rx[3],int check_record,
    gnss_range_result *out,gnss_error *error)
{
    const double c=299792458.,omega=7.2921151467e-5;double tau=.075;
    gnss_range_result r={0};gnss_satellite_state state;int converged=0,rc;
    for(int k=0;k<12;++k) {
        if((rc=gnss_gps_time_add(t,-tau,&r.transmit_time,error))) return rc;
        if(check_record && k==0) {
            gnss_ephemeris checked;
            if((rc=gnss_eph_quantize(e,&checked,error))) return rc;
        }
        if((rc=satellite_state(e,r.transmit_time,&state,error))) return rc;
        double a=omega*tau,ca=cos(a),sa=sin(a);
        r.satellite_rx_frame_m[0]=ca*state.position_m[0]+sa*state.position_m[1];
        r.satellite_rx_frame_m[1]=-sa*state.position_m[0]+ca*state.position_m[1];
        r.satellite_rx_frame_m[2]=state.position_m[2];
        double dx=r.satellite_rx_frame_m[0]-rx[0],dy=r.satellite_rx_frame_m[1]-rx[1],dz=r.satellite_rx_frame_m[2]-rx[2];
        r.geometric_m=hypot(hypot(dx,dy),dz);double next=r.geometric_m/c;
        if(fabs(next-tau)<1e-13) {converged=1;break;}
        tau=next;
    }
    if(!converged) return gnss_fail(error,GNSS_E_RANGE,0,"Light-time solve failed");
    r.satellite_clock_s=state.clock_s;r.pseudorange_m=r.geometric_m-c*state.clock_s;
    if((rc=gnss_gps_time_add(r.transmit_time,state.clock_s,&r.signal_time,error))) return rc;
    *out=r;return 0;
}
static double poly3(const double coeff[4],double x)
{
    return coeff[0]+x*(coeff[1]+x*(coeff[2]+x*coeff[3]));
}

static void atmosphere_delay(gnss_gps_time time,const double rx[3],const gnss_atmosphere *model,gnss_range_result *range)
{
    if(!model || !model->models) return;
    const double ecc2=6.6943799901413165e-3;
    const double a=6378137.,p=hypot(rx[0],rx[1]),lon=atan2(rx[1],rx[0]);
    double lat=atan2(rx[2],p*(1-ecc2));
    for(unsigned k=0;k<8;++k) {
        double sin_lat=sin(lat),n=a/sqrt(1-ecc2*sin_lat*sin_lat);
        double next=atan2(rx[2]+ecc2*n*sin_lat,p);
        if(fabs(next-lat)<1e-13) break;
        lat=next;
    }
    const double sl=sin(lat),cl=cos(lat),so=sin(lon),co=cos(lon);
    double x=range->satellite_rx_frame_m[0]-rx[0],y=range->satellite_rx_frame_m[1]-rx[1];
    double z=range->satellite_rx_frame_m[2]-rx[2],local_x=co*x+so*y;
    double east=-so*x+co*y,north=-sl*local_x+cl*z,up=cl*local_x+sl*z;
    double az=atan2(east,north),el=atan2(up,hypot(east,north));
    // Cap slant mapping at the 5-degree model floor, including tracks below it.
    el=fmax(el,5.*GNSS_PI/180.);
    if(model->models&GNSS_PROPAGATION_TROPOSPHERE) {
        const double height=fmax(0.,p*cl+rx[2]*sl-a*sqrt(1.-ecc2*sl*sl));
        // Continue smoothly in pressure above the standard-atmosphere lapse layer.
        const double h=fmin(height,11000.);
        const double temp=288.16-.0065*h;
        const double extend=exp(-fmax(0.,height-h)/6340.);
        const double pressure=1013.25*pow(1.-2.2557e-5*h,5.2568)*extend;
        const double vapor=6.108*.7*exp((17.15*temp-4684.)/(temp-38.45))*extend;
        range->troposphere_m=(.0022768*pressure/(1.-.00266*cos(2.*lat)-.00028*h/1000.)
                              +.002277*(1255./temp+.05)*vapor)/sin(el);
    }
    if(model->models&GNSS_PROPAGATION_IONOSPHERE) {
        // GPS L1 single-frequency algorithm, IS-GPS-200N §20.3.3.5.2.5.
        const double elev=el/GNSS_PI,psi=.0137/(elev+.11)-.022;
        const double phi=fmax(-.416,fmin(.416,lat/GNSS_PI+psi*cos(az)));
        const double lambda=lon/GNSS_PI+psi*sin(az)/cos(GNSS_PI*phi);
        const double magnetic=phi+.064*cos((lambda-1.617)*GNSS_PI);
        const double local=43200.*lambda+time.tow;
        const double day=local-86400.*floor(local/86400.);
        const double period=fmax(72000.,poly3(model->gps_beta,magnetic));
        const double phase=2.*GNSS_PI*(day-50400.)/period;
        const double factor=.53-elev;
        const double amplitude=fmax(0.,poly3(model->gps_alpha,magnetic));
        const double phase2=phase*phase;
        range->ionosphere_m=299792458.*(1.+16.*factor*factor*factor)*
            (5e-9+(fabs(phase)<1.57?amplitude*(1.-phase2/2.+phase2*phase2/24.):0.));
    }
}

static int validate_receiver(const double rx[3],const double velocity[3],
    const gnss_atmosphere *model,gnss_error *error)
{
    double norm=0;
    for(int k=0;k<3;++k) {
        if(!isfinite(rx[k]) || (velocity && !isfinite(velocity[k]))) return gnss_fail(error,GNSS_E_RANGE,0,"Nonfinite receiver state");
        norm+=rx[k]*rx[k];
    }
    if(!isfinite(norm) || norm>1e20 || (model && model->models && norm<1e12))
        return gnss_fail(error,GNSS_E_RANGE,0,"Receiver outside supported range");
    if(model && (model->models&~GNSS_PROPAGATION_NOMINAL))
        return gnss_fail(error,GNSS_E_ARGUMENT,0,"Unknown propagation model");
    if(model && (model->models&GNSS_PROPAGATION_IONOSPHERE))
        for(unsigned k=0;k<4;++k)
            if(!isfinite(model->gps_alpha[k]) || !isfinite(model->gps_beta[k]))
                return gnss_fail(error,GNSS_E_ARGUMENT,0,"Nonfinite GPS ionosphere coefficients");
    return 0;
}

static int delay_signal_time(gnss_gps_time *time,double group_delay,gnss_error *error)
{
    return group_delay==0. ? 0 : gnss_gps_time_add(*time,-group_delay/299792458.,time,error);
}

int gnss_signal_time_at(const gnss_ephemeris *e,gnss_gps_time t,const double rx[3],
    const gnss_atmosphere *model,gnss_gps_time *out,gnss_error *error)
{
    if(!e || !rx || !out) return gnss_fail(error,GNSS_E_ARGUMENT,0,"Missing range input/output");
    gnss_range_result r;
    int rc=validate_receiver(rx,NULL,model,error);
    if(rc || (rc=solve(e,t,rx,1,&r,error))) return rc;
    atmosphere_delay(t,rx,model,&r);
    rc=delay_signal_time(&r.signal_time,r.troposphere_m+r.ionosphere_m,error);
    if(rc) return rc;
    *out=r.signal_time;return gnss_fail(error,0,0,"");
}

int gnss_range_at_with_atmosphere(const gnss_ephemeris *e,gnss_gps_time t,const double rx[3],const double velocity[3],
    const gnss_atmosphere *model,gnss_range_result *out,gnss_error *error)
{
    if(!e || !rx || !velocity || !out) return gnss_fail(error,GNSS_E_ARGUMENT,0,"Missing range input/output");
    gnss_range_result r,before,after;
    int rc=validate_receiver(rx,velocity,model,error);
    if(rc || (rc=solve(e,t,rx,1,&r,error))) return rc;
    const double delta=.01;double a[3],b[3];gnss_gps_time earlier,later;
    for(int k=0;k<3;++k) {a[k]=rx[k]-velocity[k]*delta;b[k]=rx[k]+velocity[k]*delta;}
    if((rc=gnss_gps_time_add(t,-delta,&earlier,error)) || (rc=gnss_gps_time_add(t,delta,&later,error))
       || (rc=solve(e,earlier,a,0,&before,error)) || (rc=solve(e,later,b,0,&after,error))) return rc;
    atmosphere_delay(t,rx,model,&r);
    atmosphere_delay(earlier,a,model,&before);
    atmosphere_delay(later,b,model,&after);
    const double c=299792458.;
    double geometric_rate=(after.pseudorange_m-before.pseudorange_m)/(2*delta);
    double neutral_rate=(after.troposphere_m-before.troposphere_m)/(2*delta);
    double dispersive_rate=(after.ionosphere_m-before.ionosphere_m)/(2*delta);
    r.carrier_range_m=r.pseudorange_m+r.troposphere_m-r.ionosphere_m;
    const double group_delay=r.troposphere_m+r.ionosphere_m;
    r.pseudorange_m+=group_delay;
    r.pseudorange_rate_mps=geometric_rate+neutral_rate+dispersive_rate;
    r.doppler_hz=-(geometric_rate+neutral_rate-dispersive_rate)*1575.42e6/c;
    const double group_doppler=-r.pseudorange_rate_mps*1575.42e6/c;
    r.code_hz=1.023e6+group_doppler/1540.;
    if(!isfinite(r.code_hz) || r.code_hz<=0 || !isfinite(r.doppler_hz) || !isfinite(r.pseudorange_m))
        return gnss_fail(error,GNSS_E_RANGE,0,"Invalid computed propagation");
    if((rc=delay_signal_time(&r.signal_time,group_delay,error))) return rc;
    *out=r;return gnss_fail(error,0,0,"");
}

int gnss_range_at(const gnss_ephemeris *e,gnss_gps_time t,const double rx[3],const double velocity[3],
    gnss_range_result *out,gnss_error *error)
{
    return gnss_range_at_with_atmosphere(e,t,rx,velocity,NULL,out,error);
}
