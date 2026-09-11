import PropTypes from 'prop-types';

import styled from 'styled-components';
import oc from 'open-color';
import { media, transitions } from 'helpers/style-utils';
import CSSTransitionGroup from 'react-transition-group/CSSTransitionGroup';

import { Layout, Blank } from 'components';
import Item from './Item';

const Wrapper = styled.div`
  display: block;
  margin: 1rem 0.5rem;
  padding-bottom: 4rem;

  ${media.mobile`
    margin: 0.5rem 0.25rem;
  `}

  .tariffPlan-enter {
    animation: ${transitions.stretchOut} .3s ease-in;
    animation-fill-mode: forwards;
  }

  .tariffPlan-leave {
    animation: ${transitions.shrinkIn} .15s ease-in;
    animation-fill-mode: forwards;
  }
`

const propTypes = {
  plans: PropTypes.arrayOf(PropTypes.object),
  onView: PropTypes.func,
  onEdit: PropTypes.func,
  onDelete: PropTypes.func,
  search: PropTypes.string
}

const List = ({ plans, deletedPlanId, onView, onEdit, onDelete, search }) => {
  function pred(p){
    if (p.plan_id && p.plan_id.indexOf(search) !== -1) {
      return true;
    }
  }
  const tariffPlanList = plans
    .filter(pred)
    .sort(
      (a,b) => {
        if(a.plan_id > b.plan_id) return 1;
        if (a.plan_id < b.plan_id) return -1;
        return 0;
      }
    )
    .map(tariffPlan =>
      <Item
        key={tariffPlan.plan_id}
        tariffPlan={tariffPlan}
        disabled={deletedPlanId === tariffPlan.plan_id}
        onView={onView}
        onEdit={onEdit}
        onDelete={onDelete} />
    );

  return (
    <Wrapper>
      <CSSTransitionGroup
        transitionName="tariffPlan"
        transitionEnterTimeout={300}
        transitionLeaveTimeout={150}>
        {tariffPlanList}
      </CSSTransitionGroup>
    </Wrapper>
  )
}

List.propTypes = propTypes;

export default List;
